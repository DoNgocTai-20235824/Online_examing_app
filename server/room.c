#include "room.h"
#include "db/db_query.h"
#include "exam.h"
#include "logger.h"
#include "status.h"
#include <stdio.h>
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
    snprintf(p->username, sizeof(p->username), "%s", username);
    p->submitted = 0;
}

static int all_submitted(const Room *room){
    for(int i = 0; i < room->member_count; i++)
        if(!room->members[i].submitted) return 0;
    return 1;
}

/* Người chưa nộp được 0 điểm. Lỗi CSDL thì giữ RUNNING để nhịp timer sau thử lại. */
static void finish_room(Room *room, time_t now, const char *reason,
                        ExamNotice *notices, size_t cap, size_t *count){
    for(int i = 0; i < room->member_count; i++){
        Participant *p = &room->members[i];
        if(p->submitted) continue;
        int status = db_save_result(room->id, p->username, 0, room->num_questions, (long)now);
        if(status != ST_OK && status != ST_SUBMIT_REJECTED) return;
        p->submitted = 1;
        if(*count < cap){
            ExamNotice *n = &notices[(*count)++];
            memcpy(n->username, p->username, sizeof(n->username));
            n->room_id = room->id;
            n->total = room->num_questions;
        }
    }
    if(db_set_room_status(room->id, "finished") != ST_OK) return;
    room->state = ROOM_FINISHED;
    log_event("FINISH_ROOM", room->id, NULL, reason);
}

int room_create(ClientSession *owner, const char *name, int num_questions,
                int duration, int *out_room_id){
    if(!valid_room_name(name) || num_questions < 1 || num_questions > MAX_EXAM_QUESTIONS ||
       duration < MIN_EXAM_SECONDS || duration > MAX_EXAM_SECONDS)
        return ST_BAD_REQUEST;

    int status = ST_ROOM_BAD_STATE;
    pthread_mutex_lock(&g_lock);
    if(!active_room(owner->username)){
        int id;
        Room *room = new_room_slot();
        status = room ? db_create_room(name, owner->user_id, num_questions, duration, &id)
                      : ST_UNKNOWN_ERROR;
        if(status == ST_OK){
            if(room == &g_rooms[g_room_count]) g_room_count++;
            memset(room, 0, sizeof(*room));
            room->id = id;
            snprintf(room->name, sizeof(room->name), "%s", name);
            snprintf(room->owner, sizeof(room->owner), "%s", owner->username);
            room->num_questions = num_questions;
            room->duration = duration;
            room->state = ROOM_WAITING;
            add_member(room, owner->username);
            owner->current_room_id = id;
            *out_room_id = id;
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
    int count = db_get_random_questions(room->num_questions, NULL, questions);
    if(count < 0) return ST_UNKNOWN_ERROR;
    if(count < room->num_questions) return ST_NOT_ENOUGH_QUESTIONS;
    if(!exam_format(questions, count, room->duration, payload, cap) ||
       db_set_room_status(room->id, "running") != ST_OK)
        return ST_UNKNOWN_ERROR;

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

int room_submit_exam(ClientSession *member, const char *answers, time_t now,
                     int *out_correct, int *out_total){
    int status;
    pthread_mutex_lock(&g_lock);
    // Phòng đang thi; nếu không có thì phòng gần nhất (để báo 208 khi nộp trễ)
    Room *room = active_room(member->username);
    if(!room) room = find_room(member->current_room_id);
    Participant *p = room ? find_member(room, member->username) : NULL;

    if(!p)
        status = ST_NO_PERMISSION;
    else if(room->state != ROOM_RUNNING || p->submitted ||
            now > room->end_time + SUBMIT_GRACE_SEC)
        status = ST_SUBMIT_REJECTED;
    else {
        int total = room->num_questions;
        int correct = exam_grade(room->answers, answers, total);
        status = correct < 0 ? ST_BAD_REQUEST
                             : db_save_result(room->id, member->username, correct, total, (long)now);
        if(status == ST_OK){
            p->submitted = 1;
            member->current_room_id = room->id;
            *out_correct = correct;
            *out_total = total;
            size_t unused = 0;
            if(all_submitted(room)) finish_room(room, now, "reason=all_submitted", NULL, 0, &unused);
        }
    }
    pthread_mutex_unlock(&g_lock);
    return status;
}

size_t room_tick(time_t now, ExamNotice *notices, size_t cap){
    size_t count = 0;
    pthread_mutex_lock(&g_lock);
    for(int i = 0; i < g_room_count; i++){
        Room *room = &g_rooms[i];
        if(room->state != ROOM_RUNNING) continue;
        if(now > room->end_time + SUBMIT_GRACE_SEC)
            finish_room(room, now, "reason=time_up", notices, cap, &count);
        else if(all_submitted(room))        // Lần kết thúc trước gặp lỗi CSDL
            finish_room(room, now, "reason=all_submitted", notices, cap, &count);
    }
    pthread_mutex_unlock(&g_lock);
    return count;
}

void room_leave(ClientSession *member){
    pthread_mutex_lock(&g_lock);
    Room *room = active_room(member->username);
    if(room && room->state == ROOM_WAITING && strcmp(room->owner, member->username) != 0){
        Participant *p = find_member(room, member->username);
        *p = room->members[--room->member_count];
    }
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
           text_append(out, cap, &len, "%d|%s|%s|%d|%s\n", r->id, r->name, r->owner,
                       r->member_count, r->state == ROOM_WAITING ? "WAITING" : "RUNNING"))
            count++;
    }
    // Phòng đã kết thúc đọc từ CSDL nên vẫn còn sau khi khởi động lại server.
    // Vẫn giữ khóa để một phòng vừa kết thúc không bị liệt kê hai lần.
    int finished = db_list_finished_rooms(out, cap, &len);
    pthread_mutex_unlock(&g_lock);
    return finished < 0 ? -1 : count + finished;
}
