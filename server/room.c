#include "room.h"
#include "db/db_query.h"
#include "exam.h"
#include "logger.h"
#include "status.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Room g_rooms[MAX_ROOMS];
static int g_room_count;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

/* Các hàm static trong file này được gọi khi đang giữ g_lock */

static Room *find_room(int room_id){
    for(int i = 0; i < g_room_count; i++)
        if(g_rooms[i].id == room_id) return &g_rooms[i];
    return NULL;
}

static Participant *find_member(Room *room, const char *username){
    for(int i = 0; i < room->member_count; i++)
        if(strcmp(room->members[i].username, username) == 0) return &room->members[i];
    return NULL;
}

/* Tìm theo tên nên vẫn đúng sau khi đăng nhập lại; bỏ qua phòng đã kết thúc */
static Room *active_room(const char *username){
    for(int i = 0; i < g_room_count; i++)
        if(g_rooms[i].state != ROOM_FINISHED && find_member(&g_rooms[i], username))
            return &g_rooms[i];
    return NULL;
}

int room_is_running_for(const char *username){
    pthread_mutex_lock(&g_lock);
    Room *room = active_room(username);
    int running = room && room->state == ROOM_RUNNING;
    pthread_mutex_unlock(&g_lock);
    return running;
}

/* Ô trống, hoặc ô của phòng cũ nhất đã kết thúc */
static Room *new_room_slot(void){
    if(g_room_count < MAX_ROOMS) return &g_rooms[g_room_count];
    Room *oldest = NULL;
    for(int i = 0; i < g_room_count; i++)
        if(g_rooms[i].state == ROOM_FINISHED && (!oldest || g_rooms[i].id < oldest->id))
            oldest = &g_rooms[i];
    return oldest;
}

static void add_member(Room *room, const char *username){
    Participant *p = &room->members[room->member_count++];
    memset(p, 0, sizeof(*p));
    snprintf(p->username, sizeof(p->username), "%s", username);
    memset(p->draft, ANSWER_BLANK, (size_t)room->num_questions);
}

static void remove_member(Room *room, Participant *p){
    *p = room->members[--room->member_count];
}

static int record_submission(Room *room, Participant *p, time_t submitted_at){
    int score = exam_grade(room->answers, p->draft, room->num_questions);
    int status = db_save_result(room->id, p->username, score, room->num_questions, (long)submitted_at);
    if(status == ST_OK){
        p->correct = score;
        p->submitted = 1;
    }
    return status;
}

/* Thu bài trong một giao dịch: ghi từng bài phải chờ đĩa từng lần, phòng đông sẽ
   làm nghẽn server vì đang giữ g_lock. Nếu ghi CSDL thất bại, giữ RUNNING để timer thử lại. */
static void finish_room(Room *room, ExamNotice *notices, size_t cap, size_t *count){
    ExamScore scores[MAX_ROOM_MEMBERS];
    int pending = 0;
    for(int i = 0; i < room->member_count; i++){
        Participant *p = &room->members[i];
        if(p->submitted) continue;
        p->correct = exam_grade(room->answers, p->draft, room->num_questions);
        scores[pending++] = (ExamScore){ p->username, p->correct };
    }
    if(db_finish_room(room->id, scores, pending, room->num_questions,
                      (long)room->end_time) != ST_OK) return;
    room->state = ROOM_FINISHED;
    for(int i = 0; i < room->member_count && *count < cap; i++){
        const Participant *p = &room->members[i];
        ExamNotice *n = &notices[(*count)++];
        memcpy(n->username, p->username, sizeof(n->username));
        n->room_id = room->id;
        n->correct = p->correct;
        n->total = room->num_questions;
    }
    free(room->exam_body);
    room->exam_body = NULL;
    log_event("FINISH_ROOM", room->id, NULL, "reason=time_up");
}

static void open_room(Room *room, const WaitingRoom *info){
    memset(room, 0, sizeof(*room));
    room->id = info->id;
    memcpy(room->name, info->name, sizeof(room->name));
    memcpy(room->owner, info->owner, sizeof(room->owner));
    room->subject_id = info->subject_id;
    memcpy(room->subject, info->subject, sizeof(room->subject));
    room->num_questions = info->num_questions;
    room->duration = info->duration;
    room->state = ROOM_WAITING;
    add_member(room, info->owner);
}

int room_restore_waiting(void){
    static WaitingRoom saved[MAX_ROOMS];
    pthread_mutex_lock(&g_lock);
    int count = db_load_waiting_rooms(saved, MAX_ROOMS);
    for(int i = 0; i < count; i++) open_room(&g_rooms[i], &saved[i]);
    if(count > 0) g_room_count = count;
    pthread_mutex_unlock(&g_lock);
    return count;
}

int room_create(ClientSession *owner, const char *name, int num_questions,
                int duration, int subject_id, int *out_room_id){
    if(!valid_room_name(name) || num_questions < 1 || num_questions > MAX_EXAM_QUESTIONS ||
       duration < MIN_EXAM_SECONDS || duration > MAX_EXAM_SECONDS)
        return ST_BAD_REQUEST;

    WaitingRoom info = { .num_questions = num_questions, .duration = duration, .subject_id = subject_id };
    snprintf(info.name, sizeof(info.name), "%s", name);
    snprintf(info.owner, sizeof(info.owner), "%s", owner->username);
    int available;
    int status = db_get_subject(subject_id, info.subject, &available);
    if(status != ST_OK) return status;

    status = ST_ROOM_BAD_STATE;
    pthread_mutex_lock(&g_lock);
    if(!active_room(owner->username)){
        Room *room = new_room_slot();
        status = room ? db_create_room(name, owner->user_id, num_questions, duration, subject_id, &info.id)
                      : ST_UNKNOWN_ERROR;
        if(status == ST_OK){
            if(room == &g_rooms[g_room_count]) g_room_count++;
            open_room(room, &info);
            owner->current_room_id = info.id;
            *out_room_id = info.id;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return status;
}

int room_join(ClientSession *member, int room_id){
    int status = ST_OK;
    pthread_mutex_lock(&g_lock);
    Room *room = find_room(room_id);
    if(!room)
        status = ST_ROOM_NOT_FOUND;
    else if(room->state != ROOM_WAITING || room->member_count == MAX_ROOM_MEMBERS ||
            active_room(member->username))
        status = ST_ROOM_BAD_STATE;
    else {
        add_member(room, member->username);
        member->current_room_id = room_id;
    }
    pthread_mutex_unlock(&g_lock);
    return status;
}

static int start_room(Room *room, char *payload, size_t cap){
    Question questions[MAX_EXAM_QUESTIONS];
    int count = db_get_random_questions(room->num_questions, NULL, room->subject_id, questions);
    if(count < 0) return ST_UNKNOWN_ERROR;
    if(count < room->num_questions) return ST_NOT_ENOUGH_QUESTIONS;
    if(!exam_format(questions, count, room->duration, room->id, payload, cap)) return ST_UNKNOWN_ERROR;

    // Giữ lại phần câu hỏi (sau dòng đầu) để gửi lại cho người bị mất kết nối
    char *body = strdup(strchr(payload, '\n') + 1);
    if(!body || db_set_room_status(room->id, "running") != ST_OK){
        free(body);
        return ST_UNKNOWN_ERROR;
    }
    room->exam_body = body;

    for(int i = 0; i < count; i++) room->answers[i] = questions[i].answer;
    room->state = ROOM_RUNNING;
    room->end_time = time(NULL) + room->duration;
    return ST_OK;
}

int room_start_exam(ClientSession *owner, char *payload, size_t cap, Room *out){
    int status;
    pthread_mutex_lock(&g_lock);
    Room *room = active_room(owner->username);
    if(!room)
        status = ST_ROOM_NOT_FOUND;
    else if(strcmp(room->owner, owner->username) != 0)
        status = ST_NO_PERMISSION;
    else if(room->state != ROOM_WAITING)
        status = ST_ROOM_BAD_STATE;
    else
        status = start_room(room, payload, cap);
    if(status == ST_OK){
        owner->current_room_id = room->id;
        *out = *room;
    }
    pthread_mutex_unlock(&g_lock);
    return status;
}

static int update_answers(ClientSession *member, const char *answers, time_t now, int submit){
    // Phòng đang thi; nếu không có thì phòng gần nhất (để báo 208 khi nộp trễ)
    Room *room = active_room(member->username);
    if(!room) room = find_room(member->current_room_id);
    Participant *p = room ? find_member(room, member->username) : NULL;

    if(!p) return ST_NO_PERMISSION;
    if(room->state != ROOM_RUNNING || p->submitted || now >= room->end_time)
        return ST_SUBMIT_REJECTED;
    if(!valid_answers(answers, room->num_questions)) return ST_BAD_REQUEST;

    memcpy(p->draft, answers, (size_t)room->num_questions + 1);
    member->current_room_id = room->id;
    return submit ? record_submission(room, p, now) : ST_OK;
}

int room_save_answers(ClientSession *member, const char *answers, time_t now){
    pthread_mutex_lock(&g_lock);
    int status = update_answers(member, answers, now, 0);
    pthread_mutex_unlock(&g_lock);
    return status;
}

int room_submit_exam(ClientSession *member, const char *answers, time_t now){
    pthread_mutex_lock(&g_lock);
    int status = update_answers(member, answers, now, 1);
    pthread_mutex_unlock(&g_lock);
    return status;
}

int room_resume_exam(ClientSession *member, time_t now, char *payload, size_t cap, int *out_room_id){
    int status;
    pthread_mutex_lock(&g_lock);
    Room *room = active_room(member->username);
    if(!room)
        status = ST_ROOM_NOT_FOUND;
    else if(room->state != ROOM_RUNNING)
        status = ST_ROOM_BAD_STATE;
    else if(find_member(room, member->username)->submitted || now >= room->end_time)
        status = ST_SUBMIT_REJECTED;
    else {
        size_t len = 0;
        const Participant *p = find_member(room, member->username);
        status = text_append(payload, cap, &len, "%d|%d|%d|%d|%s\n%s", ST_OK, room->num_questions,
                             (int)(room->end_time - now), room->id, p->draft, room->exam_body)
                 ? ST_OK : ST_UNKNOWN_ERROR;
    }
    if(room) *out_room_id = room->id;
    if(status == ST_OK) member->current_room_id = room->id;
    pthread_mutex_unlock(&g_lock);
    return status;
}

int room_quit(ClientSession *member, Room *out){
    int status = ST_OK;
    pthread_mutex_lock(&g_lock);
    Room *room = active_room(member->username);
    if(!room)
        status = ST_ROOM_NOT_FOUND;
    else {
        *out = *room;
        if(room->state != ROOM_WAITING)
            status = ST_ROOM_BAD_STATE;
        else if(strcmp(room->owner, member->username) != 0)
            remove_member(room, find_member(room, member->username));
        else if((status = db_delete_waiting_room(room->id)) == ST_OK)
            *room = g_rooms[--g_room_count];
    }
    if(status == ST_OK) member->current_room_id = -1;
    pthread_mutex_unlock(&g_lock);
    return status;
}

size_t room_tick(time_t now, ExamNotice *notices, size_t cap){
    size_t count = 0;
    pthread_mutex_lock(&g_lock);
    for(int i = 0; i < g_room_count; i++){
        Room *room = &g_rooms[i];
        if(room->state == ROOM_RUNNING && now >= room->end_time)
            finish_room(room, notices, cap, &count);
    }
    pthread_mutex_unlock(&g_lock);
    return count;
}

void room_leave(ClientSession *member){
    pthread_mutex_lock(&g_lock);
    Room *room = active_room(member->username);
    if(room && room->state == ROOM_WAITING && strcmp(room->owner, member->username) != 0)
        remove_member(room, find_member(room, member->username));
    member->current_room_id = -1;
    pthread_mutex_unlock(&g_lock);
}

int room_format_list(char *out, size_t cap){
    size_t len = 0;
    int count = 0;
    out[0] = '\0';
    pthread_mutex_lock(&g_lock);
    for(int i = 0; i < g_room_count; i++){
        const Room *r = &g_rooms[i];
        if(r->state != ROOM_FINISHED &&
           text_append(out, cap, &len, "%d|%s|%s|%s|%d|%s\n", r->id, r->name, r->subject, r->owner,
                       r->member_count, r->state == ROOM_WAITING ? "WAITING" : "RUNNING"))
            count++;
    }
    // Vẫn giữ khóa để một phòng vừa kết thúc không bị liệt kê hai lần.
    int finished = db_list_finished_rooms(out, cap, &len);
    pthread_mutex_unlock(&g_lock);
    return finished < 0 ? -1 : count + finished;
}
