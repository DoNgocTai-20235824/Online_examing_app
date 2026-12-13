#include "room.h"
#include "status.h"
#include "db/db_query.h"
#include "grade.h"
#include <stdio.h>
#include <time.h>
#include <string.h>
#include <unistd.h>

/*
 * Lock nesting order: g_lock -> ClientSession.send_lock -> db_lock.
 * A code path may skip locks it does not need, but must never acquire an
 * earlier lock while holding a later one. DB helpers acquire db_lock
 * internally; room operations already holding g_lock therefore follow
 * g_lock -> db_lock. Socket replies are sent after releasing g_lock.
 */
static int format_exam_questions(const Question *questions, int count,
                                 int duration, char *out, size_t capacity,
                                 size_t *out_len){
    if(!questions || count <= 0 || !out || capacity == 0 || !out_len)
        return -1;

    out[0] = '\0';
    int n = snprintf(out, capacity, "%d|%d|%d\n", ST_OK, count, duration);
    if(n < 0 || (size_t)n >= capacity || (size_t)n > MAX_PAYLOAD_SIZE){
        out[0] = '\0';
        return -1;
    }
    size_t len = (size_t)n;

    for(int i = 0; i < count; i++){
        char content[MAX_TEXT_LEN], options[4][MAX_OPTION_LEN];
        const char *fields[5] = {questions[i].content,
                                 questions[i].options[0],
                                 questions[i].options[1],
                                 questions[i].options[2],
                                 questions[i].options[3]};
        char *destinations[5] = {content, options[0], options[1],
                                 options[2], options[3]};
        const size_t field_capacities[5] = {
            sizeof(content), sizeof(options[0]), sizeof(options[1]),
            sizeof(options[2]), sizeof(options[3])
        };
        for(int field = 0; field < 5; field++){
            size_t field_len = strnlen(fields[field], field_capacities[field] - 1);
            for(size_t j = 0; j < field_len; j++){
                char c = fields[field][j];
                destinations[field][j] =
                    c == '|' ? '/' : (c == '\n' || c == '\r') ? ' ' : c;
            }
            destinations[field][field_len] = '\0';
        }

        n = snprintf(out + len, capacity - len, "%d|%s|%s|%s|%s|%s\n",
                     questions[i].id, content, options[0], options[1],
                     options[2], options[3]);
        if(n < 0 || (size_t)n >= capacity - len ||
           len + (size_t)n > MAX_PAYLOAD_SIZE){
            out[0] = '\0';
            return -1;
        }
        len += (size_t)n;
    }

    *out_len = len;
    return 0;
}

static Room g_rooms[MAX_ROOMS];
static size_t g_room_count;

pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static int valid_room_name(const char *name){
    if(!name || name[0] == '\0') return 0;
    size_t len = strnlen(name, ROOM_NAME_MAX + 1);
    if(len == 0 || len > ROOM_NAME_MAX) return 0;
    for(size_t i = 0; i < len; i++){
        if(name[i] == '|' || name[i] == '\n' || name[i] == '\r' ||
           (unsigned char)name[i] < 32 || (unsigned char)name[i] == 127)
            return 0;
    }
    return 1;
}

static int add_member_unlocked(Room *room, const char *username, int fd){
    for(int i = 0; i < room->member_count; i++){
        if(strcmp(username, room->members[i].username) == 0){
            room->members[i].fd = fd;
            return 0;
        }
    }
    if(room->member_count >= MAX_ROOM_MEMBERS) return -1;

    Participant *participant = &room->members[room->member_count++];
    memset(participant, 0, sizeof(*participant));
    snprintf(participant->username, sizeof(participant->username), "%s", username);
    participant->fd = fd;
    return 0;
}

static int remove_member_unlocked(Room *room, const char *username){
    for(int i = 0; i < room->member_count; i++){
        if(strcmp(username, room->members[i].username) == 0){
            for(int j = i; j < room->member_count - 1; j++)
                room->members[j] = room->members[j + 1];
            room->member_count--;
            memset(&room->members[room->member_count], 0,
                   sizeof(room->members[room->member_count]));
            return 0;
        }
    }
    return -1;
}

int room_create(ClientSession *owner, const char *name, int num_questions,
                int duration, int *out_room_id){
    if(!owner || !owner->is_authencated || owner->username[0] == '\0')
        return ST_NOT_LOGGED_IN;
    if(!valid_room_name(name) ||
       num_questions < 1 || num_questions > MAX_ROOM_QUESTIONS ||
       duration < 30 || duration > 3600)
        return ST_BAD_REQUEST;
    pthread_mutex_lock(&g_lock);
    if(owner->current_room_id != -1){
        pthread_mutex_unlock(&g_lock);
        return ST_ROOM_BAD_STATE;
    }
    if(g_room_count == MAX_ROOMS){
        pthread_mutex_unlock(&g_lock);
        return ST_UNKNOWN_ERROR;
    }

    int room_id;
    int db_status = db_create_room(name, owner->user_id, num_questions,
                                   duration, &room_id);
    if(db_status != ST_OK){
        pthread_mutex_unlock(&g_lock);
        return db_status;
    }

    Room *room = &g_rooms[g_room_count];
    memset(room, 0, sizeof(*room));
    room->id = room_id;
    snprintf(room->name, sizeof(room->name), "%s", name);
    snprintf(room->owner, sizeof(room->owner), "%s", owner->username);
    room->num_questions = num_questions;
    room->duration = duration;
    room->state = ROOM_WAITING;
    room->members[0].fd = owner->sockfd;
    snprintf(room->members[0].username, sizeof(room->members[0].username),
             "%s", owner->username);
    room->member_count = 1;
    owner->current_room_id = room->id;
    g_room_count++;
    if(out_room_id) *out_room_id = room->id;
    pthread_mutex_unlock(&g_lock);
    return ST_OK;
}

int room_join(ClientSession *member, int room_id){
    if(!member || !member->is_authencated || member->username[0] == '\0')
        return ST_NOT_LOGGED_IN;
    if(room_id <= 0) return ST_BAD_REQUEST;

    pthread_mutex_lock(&g_lock);
    if(member->current_room_id != -1){
        pthread_mutex_unlock(&g_lock);
        return ST_ROOM_BAD_STATE;
    }

    Room *target = NULL;
    for(size_t i = 0; i < g_room_count; i++){
        if(g_rooms[i].id == room_id){
            target = &g_rooms[i];
            break;
        }
    }
    if(!target){
        pthread_mutex_unlock(&g_lock);
        return ST_ROOM_NOT_FOUND;
    }
    if(target->state != ROOM_WAITING){
        pthread_mutex_unlock(&g_lock);
        return ST_ROOM_BAD_STATE;
    }

    for(size_t i = 0; i < g_room_count; i++){
        if(&g_rooms[i] != target &&
           room_find_member(&g_rooms[i], member->username)){
            pthread_mutex_unlock(&g_lock);
            return ST_ROOM_BAD_STATE;
        }
    }
    if(add_member_unlocked(target, member->username, member->sockfd) != 0){
        pthread_mutex_unlock(&g_lock);
        return ST_ROOM_BAD_STATE;
    }

    member->current_room_id = room_id;
    pthread_mutex_unlock(&g_lock);
    return ST_OK;
}

int room_start_exam(ClientSession *owner, char *out_payload,
                    size_t payload_capacity, size_t *out_payload_len,
                    int *out_question_count){
    if(!owner || !owner->is_authencated || owner->username[0] == '\0')
        return ST_NOT_LOGGED_IN;
    if(!out_payload || payload_capacity == 0 || !out_payload_len)
        return ST_BAD_REQUEST;
    out_payload[0] = '\0';
    *out_payload_len = 0;
    if(owner->current_room_id <= 0) return ST_ROOM_NOT_FOUND;

    pthread_mutex_lock(&g_lock);
    Room *room = NULL;
    for(size_t i = 0; i < g_room_count; i++){
        if(g_rooms[i].id == owner->current_room_id){
            room = &g_rooms[i];
            break;
        }
    }
    if(!room){
        pthread_mutex_unlock(&g_lock);
        return ST_ROOM_NOT_FOUND;
    }
    if(strcmp(room->owner, owner->username) != 0){
        pthread_mutex_unlock(&g_lock);
        return ST_NO_PERMISSION;
    }
    if(room->state != ROOM_WAITING){
        pthread_mutex_unlock(&g_lock);
        return ST_ROOM_BAD_STATE;
    }

    Question questions[MAX_ROOM_QUESTIONS];
    int question_count = db_load_questions(questions, room->num_questions, NULL);
    if(question_count < 0){
        pthread_mutex_unlock(&g_lock);
        return ST_UNKNOWN_ERROR;
    }
    if(question_count != room->num_questions){
        pthread_mutex_unlock(&g_lock);
        return ST_NOT_ENOUGH_QUESTIONS;
    }

    size_t payload_len = 0;
    if(format_exam_questions(questions, question_count, room->duration,
                             out_payload, payload_capacity, &payload_len) != 0){
        pthread_mutex_unlock(&g_lock);
        return ST_UNKNOWN_ERROR;
    }

    int status = db_update_room_state(room->id, "running");
    if(status != ST_OK){
        out_payload[0] = '\0';
        pthread_mutex_unlock(&g_lock);
        return status;
    }

    for(int i = 0; i < question_count; i++){
        room->qids[i] = questions[i].id;
        room->answers[i] = questions[i].answer;   // Giữ ở server để chấm bài
    }
    room->state = ROOM_RUNNING;
    room->start_time = time(NULL);
    room->end_time = room->start_time + room->duration;
    *out_payload_len = payload_len;
    if(out_question_count) *out_question_count = question_count;
    pthread_mutex_unlock(&g_lock);
    return ST_OK;
}

/* Tìm phòng theo id; gọi khi đang giữ g_lock */
static Room *find_room_unlocked(int room_id){
    for(size_t i = 0; i < g_room_count; i++)
        if(g_rooms[i].id == room_id) return &g_rooms[i];
    return NULL;
}

int room_submit_exam(ClientSession *member, int room_id, const char *answers,
                     time_t now, int *out_correct, int *out_total,
                     int *out_room_id){
    if(!member || !member->is_authencated || member->username[0] == '\0')
        return ST_NOT_LOGGED_IN;
    if(!answers) return ST_BAD_REQUEST;

    pthread_mutex_lock(&g_lock);
    Room *room = NULL;
    if(room_id > 0){
        room = find_room_unlocked(room_id);
        if(!room){
            pthread_mutex_unlock(&g_lock);
            return ST_ROOM_NOT_FOUND;
        }
    } else if(member->current_room_id > 0){
        room = find_room_unlocked(member->current_room_id);
    } else {
        /* Kết nối lại giữa giờ thi: phiên mới chưa có current_room_id,
           nhưng bản ghi thành viên vẫn còn trong phòng RUNNING */
        for(size_t i = 0; i < g_room_count && !room; i++)
            if(g_rooms[i].state == ROOM_RUNNING &&
               room_find_member(&g_rooms[i], member->username))
                room = &g_rooms[i];
    }
    if(out_room_id) *out_room_id = room ? room->id : room_id;

    Participant *participant = room ? room_find_member(room, member->username) : NULL;
    if(!participant){
        pthread_mutex_unlock(&g_lock);
        return ST_NO_PERMISSION;            // 205: không phải thành viên
    }
    if(room->state != ROOM_RUNNING ||
       now > room->end_time + SUBMIT_GRACE_SEC ||
       participant->submitted){
        pthread_mutex_unlock(&g_lock);
        return ST_SUBMIT_REJECTED;          // 208: chưa/không còn thi, nộp trễ, nộp lại
    }

    int total = room->num_questions;
    int correct = grade(room->answers, answers, total);
    if(correct < 0){
        pthread_mutex_unlock(&g_lock);
        return ST_BAD_REQUEST;              // Sai định dạng: chưa tính là đã nộp
    }

    /* Lưu DB trước, thành công mới đánh dấu đã nộp (thứ tự khóa g_lock -> db_lock) */
    int status = db_save_result(room->id, member->username, correct, total, (long)now);
    if(status == ST_OK || status == ST_SUBMIT_REJECTED){
        participant->submitted = 1;
        if(status == ST_OK){
            participant->correct = correct;
            participant->submit_time = now;
        }
    }
    pthread_mutex_unlock(&g_lock);

    if(status != ST_OK)
        return status == ST_SUBMIT_REJECTED ? ST_SUBMIT_REJECTED : ST_UNKNOWN_ERROR;
    if(out_correct) *out_correct = correct;
    if(out_total) *out_total = total;
    return ST_OK;
}

/* Mọi thành viên đã nộp bài? (gọi khi đang giữ g_lock) */
static int all_submitted(const Room *room){
    if(room->member_count == 0) return 0;
    for(int i = 0; i < room->member_count; i++)
        if(!room->members[i].submitted) return 0;
    return 1;
}

/* Kết thúc phòng (gọi khi đang giữ g_lock): lưu 0 điểm cho người chưa nộp,
   sau đó chuyển FINISHED trong DB và bộ nhớ để VIEW_RESULT đọc bảng điểm. */
static int finish_room_locked(Room *room, const char *reason){
    for(int i = 0; i < room->member_count; i++){
        Participant *member = &room->members[i];
        if(member->submitted) continue;

        int status = db_save_result(room->id, member->username, 0,
                                    room->num_questions, 0);
        if(status != ST_OK && status != ST_SUBMIT_REJECTED){
            fprintf(stderr,
                    "[TIMER] Could not save zero-score result for %s in room id=%d (status %d)\n",
                    member->username, room->id, status);
            return 0;
        }
        member->submitted = 1;
        member->correct = 0;
        member->submit_time = time(NULL);
    }

    int status = db_update_room_state(room->id, "finished");
    if(status != ST_OK){
        fprintf(stderr, "[TIMER] Could not finish room id=%d (status %d)\n",
                room->id, status);
        return 0;
    }
    room->state = ROOM_FINISHED;
    printf("[TIMER] Room id=%d finished (%s)\n", room->id, reason);
    return 1;
}

int room_tick(time_t now){
    int finished = 0;
    pthread_mutex_lock(&g_lock);
    size_t room_count = g_room_count;
    pthread_mutex_unlock(&g_lock);

    for(size_t i = 0; i < room_count; i++){
        struct {
            char username[ROOM_USERNAME_MAX + 1];
            int correct;
            int total;
        } notices[MAX_ROOM_MEMBERS];
        int notice_count = 0;

        pthread_mutex_lock(&g_lock);
        Room *room = &g_rooms[i];
        if(room->state == ROOM_RUNNING &&
           ((now > room->end_time + SUBMIT_GRACE_SEC) || all_submitted(room))){
            const char *reason = now > room->end_time + SUBMIT_GRACE_SEC
                               ? "time is up" : "everyone submitted";
            if(finish_room_locked(room, reason)){
                finished++;
                for(int member = 0; member < room->member_count; member++){
                    if(room->members[member].fd < 0) continue;
                    snprintf(notices[notice_count].username,
                             sizeof(notices[notice_count].username), "%s",
                             room->members[member].username);
                    notices[notice_count].correct = room->members[member].correct;
                    notices[notice_count].total = room->num_questions;
                    notice_count++;
                }
            }
        }
        pthread_mutex_unlock(&g_lock);

        for(int notice = 0; notice < notice_count; notice++){
            char payload[64];
            int payload_len = snprintf(payload, sizeof(payload), "%d|%d|%d",
                                       ST_OK, notices[notice].correct,
                                       notices[notice].total);
            if(payload_len < 0 || (size_t)payload_len >= sizeof(payload)){
                fprintf(stderr, "[TIMER] Could not format result for %s\n",
                        notices[notice].username);
                continue;
            }
            if(session_reply_by_username(notices[notice].username, OP_EXAM_RESULT,
                                         payload, (uint32_t)payload_len) < 0){
                fprintf(stderr, "[TIMER] Could not push result to %s\n",
                        notices[notice].username);
            }
        }
    }
    return finished;
}

void *timer_thread(void *arg){
    (void)arg;
    for(;;){
        sleep(1);                 // Không giữ g_lock trong lúc ngủ
        room_tick(time(NULL));
    }
    return NULL;
}

void room_leave(ClientSession *member){
    if(!member || member->current_room_id <= 0) return;

    pthread_mutex_lock(&g_lock);
    for(size_t i = 0; i < g_room_count; i++){
        if(g_rooms[i].id == member->current_room_id){
            Room *room = &g_rooms[i];
            if(room->state == ROOM_RUNNING){
                Participant *participant =
                    room_find_member(room, member->username);
                if(participant) participant->fd = -1;
            } else {
                remove_member_unlocked(room, member->username);
            }
            break;
        }
    }
    member->current_room_id = -1;
    pthread_mutex_unlock(&g_lock);
}

int room_set_state(int room_id, RoomState state){
    const char *status;
    switch(state){
        case ROOM_WAITING:  status = "waiting"; break;
        case ROOM_RUNNING:  status = "running"; break;
        case ROOM_FINISHED: status = "finished"; break;
        default: return ST_BAD_REQUEST;
    }

    pthread_mutex_lock(&g_lock);
    Room *room = NULL;
    for(size_t i = 0; i < g_room_count; i++){
        if(g_rooms[i].id == room_id){
            room = &g_rooms[i];
            break;
        }
    }
    if(!room){
        pthread_mutex_unlock(&g_lock);
        return ST_ROOM_NOT_FOUND;
    }

    int result = db_update_room_state(room_id, status);
    if(result == ST_OK) room->state = state;
    pthread_mutex_unlock(&g_lock);
    return result;
}

int room_get_snapshot(int room_id, Room *out){
    if(room_id <= 0 || !out) return -1;

    pthread_mutex_lock(&g_lock);
    for(size_t i = 0; i < g_room_count; i++){
        if(g_rooms[i].id == room_id){
            *out = g_rooms[i];
            pthread_mutex_unlock(&g_lock);
            return 1;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int room_list_snapshot(Room *out, size_t capacity, size_t *out_count){
    if(!out_count || (capacity > 0 && !out)) return -1;

    pthread_mutex_lock(&g_lock);
    *out_count = g_room_count;
    if(capacity < g_room_count){
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    if(g_room_count > 0)
        memcpy(out, g_rooms, g_room_count * sizeof(*out));
    pthread_mutex_unlock(&g_lock);
    return 0;
}

const char *room_state_name(RoomState state){
    switch(state){
        case ROOM_WAITING:  return "WAITING";
        case ROOM_RUNNING:  return "RUNNING";
        case ROOM_FINISHED: return "FINISHED";
    }
    return "UNKNOWN";
}

int room_format_list(char *buf, size_t cap, size_t *out_len){
    if(!buf || cap == 0 || !out_len) return -1;

    size_t len = 0;
    int written = 0;
    buf[0] = '\0';
    pthread_mutex_lock(&g_lock);
    for(size_t i = 0; i < g_room_count; i++){
        const Room *r = &g_rooms[i];
        int n = snprintf(buf + len, cap - len, "%d|%s|%s|%d|%s\n",
                         r->id, r->name, r->owner, r->member_count,
                         room_state_name(r->state));
        if(n < 0 || (size_t)n >= cap - len){
            buf[len] = '\0'; // bỏ dòng bị cắt dở
            break;
        }
        len += (size_t)n;
        written++;
    }
    pthread_mutex_unlock(&g_lock);
    *out_len = len;
    return written;
}

int room_add_member(Room* r, const char* username, int fd){
    if(!r || !username || username[0] == '\0') return -1;
    pthread_mutex_lock(&g_lock);
    int rc = add_member_unlocked(r, username, fd);
    pthread_mutex_unlock(&g_lock);
    return rc;
}

Participant* room_find_member(Room* r, const char* username){
    if(!r || !username) return NULL;
    for(int i = 0; i < r->member_count; i++){
        if(strcmp(r->members[i].username, username) == 0){
            return &(r->members[i]);
        }
    }
    return NULL;
}

int room_remove_member(Room* r, const char* username){
    if(!r || !username) return -1;
    pthread_mutex_lock(&g_lock);
    int rc = remove_member_unlocked(r, username);
    pthread_mutex_unlock(&g_lock);
    return rc;
}
