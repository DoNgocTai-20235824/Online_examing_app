#include "handlers.h"
#include "account.h"
#include "db/db_query.h"
#include "logger.h"
#include "practice.h"
#include "room.h"
#include "status.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *error_text(int status){
    switch(status){
        case ST_BAD_REQUEST:          return "Invalid data";
        case ST_NO_PERMISSION:        return "Permission denied";
        case ST_ROOM_NOT_FOUND:       return "Room not found";
        case ST_ROOM_BAD_STATE:       return "Room state does not allow this, or already in a room";
        case ST_SUBMIT_REJECTED:      return "Exam not running, time is up or already submitted";
        case ST_NOT_ENOUGH_QUESTIONS: return "Not enough questions";
        default:                      return "Server error";
    }
}

static void reply_list(ClientSession *s, uint16_t opcode, int count, const char *body){
    if(count < 0){
        reply_status(s, opcode, ST_UNKNOWN_ERROR, error_text(ST_UNKNOWN_ERROR));
        return;
    }
    char response[MAX_PAYLOAD_SIZE + 1];
    size_t len = 0;
    text_append(response, sizeof(response), &len, "%d|%d\n%s", ST_OK, count, body);
    reply(s, opcode, response);
}

#define LIST_BODY_CAP (MAX_PAYLOAD_SIZE - 32)       // Chừa chỗ cho dòng "100|số dòng\n"

static void handle_create_room(ClientSession *s, const char *payload){
    char input[ROOM_NAME_MAX + 32], *fields[4], text[64], subject[MAX_SUBJECT_LEN];
    int questions, duration, available = 0, room_id = -1, subject_id = ANY_SUBJECT;
    int status = ST_BAD_REQUEST;
    if(strlen(payload) < sizeof(input)){
        strcpy(input, payload);
        int columns = count_fields(input);
        if((columns == 3 || columns == 4) && split_fields(input, fields, columns) &&
           (columns == 3 || parse_int(fields[3], ANY_SUBJECT, INT_MAX, &subject_id)) &&
           parse_int(fields[1], 1, MAX_EXAM_QUESTIONS, &questions) &&
           parse_int(fields[2], MIN_EXAM_SECONDS, MAX_EXAM_SECONDS, &duration))
            status = db_get_subject(subject_id, subject, &available);
        // Báo thiếu câu ngay lúc tạo, không đợi đến khi cả phòng đã vào
        if(status == ST_OK)
            status = available < questions ? ST_NOT_ENOUGH_QUESTIONS :
                     room_create(s, fields[0], questions, duration, subject_id, &room_id);
    }
    if(status == ST_NOT_ENOUGH_QUESTIONS){
        snprintf(text, sizeof(text), "Available|%d", available);
        reply_status(s, OP_CREATE_ROOM, status, text);
        return;
    }
    s->log_room_id = room_id;
    snprintf(text, sizeof(text), "Room created|%d", room_id);
    reply_status(s, OP_CREATE_ROOM, status, status == ST_OK ? text : error_text(status));
}

static void handle_list_rooms(ClientSession *s){
    char body[LIST_BODY_CAP];
    int count = room_format_list(body, sizeof(body));
    reply_list(s, OP_LIST_ROOMS, count, body);
}

static void handle_list_subjects(ClientSession *s){
    char body[LIST_BODY_CAP] = "";
    size_t len = 0;
    int count = db_list_subjects(body, sizeof(body), &len);
    reply_list(s, OP_LIST_SUBJECTS, count, body);
}

static void handle_join_room(ClientSession *s, const char *payload){
    int room_id, status = ST_BAD_REQUEST;
    if(parse_int(payload, 1, INT_MAX, &room_id)){
        s->log_room_id = room_id;
        status = room_join(s, room_id);
    }
    reply_status(s, OP_JOIN_ROOM, status, status == ST_OK ? "Joined room" : error_text(status));
}

static void handle_start_exam(ClientSession *s){
    char exam[MAX_PAYLOAD_SIZE + 1];
    Room room;
    int status = room_start_exam(s, exam, sizeof(exam), &room);
    s->log_room_id = s->current_room_id;
    reply_status(s, OP_START_EXAM, status, status == ST_OK ? "Exam started" : error_text(status));
    if(status != ST_OK) return;

    for(int i = 0; i < room.member_count; i++)
        if(session_reply_by_username(room.members[i].username, OP_EXAM_QUESTION, exam) < 0)
            log_event("EXAM_QUESTION", room.id, room.members[i].username, "push=offline");
}

static void handle_save_answers(ClientSession *s, const char *payload){
    int status = room_save_answers(s, payload, time(NULL));
    s->log_room_id = s->current_room_id;
    reply_status(s, OP_SAVE_ANSWERS, status, status == ST_OK ? "Saved" : error_text(status));
}

static void handle_submit_exam(ClientSession *s, const char *payload){
    int status = room_submit_exam(s, payload, time(NULL));
    s->log_room_id = s->current_room_id;
    reply_status(s, OP_SUBMIT_EXAM, status, status == ST_OK ? "Submitted" : error_text(status));
}

static void handle_resume_exam(ClientSession *s){
    char exam[MAX_PAYLOAD_SIZE + 1];
    int status = room_resume_exam(s, time(NULL), exam, sizeof(exam), &s->log_room_id);
    if(status == ST_OK) reply(s, OP_RESUME_EXAM, exam);
    else                reply_status(s, OP_RESUME_EXAM, status, error_text(status));
}

static void handle_leave_room(ClientSession *s){
    Room room = { .id = -1 };
    int status = room_quit(s, &room);
    int cancelled = status == ST_OK && strcmp(room.owner, s->username) == 0;
    s->log_room_id = room.id;
    reply_status(s, OP_LEAVE_ROOM, status, status != ST_OK ? error_text(status) :
                                           cancelled ? "Room cancelled" : "Left room");
    if(!cancelled) return;

    log_event("CANCEL_ROOM", room.id, s->username, NULL);
    char text[32];
    snprintf(text, sizeof(text), "%d|%d", ST_OK, room.id);
    for(int i = 0; i < room.member_count; i++)
        if(strcmp(room.members[i].username, room.owner) != 0)
            session_reply_by_username(room.members[i].username, OP_ROOM_CANCELLED, text);
}

static void handle_view_result(ClientSession *s, const char *payload){
    int room_id, status = ST_BAD_REQUEST;
    if(parse_int(payload, 1, INT_MAX, &room_id)){
        s->log_room_id = room_id;
        status = db_check_room_finished(room_id);
    }
    if(status != ST_OK){
        reply_status(s, OP_VIEW_RESULT, status, error_text(status));
        return;
    }
    char body[LIST_BODY_CAP] = "";
    size_t len = 0;
    int count = db_get_room_results(room_id, body, sizeof(body), &len);
    reply_list(s, OP_VIEW_RESULT, count, body);
}

static void dispatch(ClientSession *s, uint16_t opcode, const char *payload){
    switch(opcode){
        case OP_PING:            reply(s, OP_PONG, "PONG");          break;
        case OP_REGISTER:        handle_register(s, payload);        break;
        case OP_LOGIN:           handle_login(s, payload);           break;
        case OP_LOGOUT:          room_leave(s); handle_logout(s);    break;
        case OP_PRACTICE_REQ:    handle_practice_req(s, payload);    break;
        case OP_PRACTICE_SUBMIT: handle_practice_submit(s, payload); break;
        case OP_CREATE_ROOM:     handle_create_room(s, payload);     break;
        case OP_LIST_ROOMS:      handle_list_rooms(s);               break;
        case OP_LIST_SUBJECTS:   handle_list_subjects(s);            break;
        case OP_JOIN_ROOM:       handle_join_room(s, payload);       break;
        case OP_START_EXAM:      handle_start_exam(s);               break;
        case OP_SUBMIT_EXAM:     handle_submit_exam(s, payload);     break;
        case OP_SAVE_ANSWERS:    handle_save_answers(s, payload);    break;
        case OP_VIEW_RESULT:     handle_view_result(s, payload);     break;
        case OP_CHANGE_PASSWORD: handle_change_password(s, payload); break;
        case OP_LEAVE_ROOM:      handle_leave_room(s);               break;
        case OP_RESUME_EXAM:     handle_resume_exam(s);              break;
        default: reply_status(s, OP_ERROR, ST_BAD_REQUEST, "Unknown opcode");
    }
}

void handle_request(ClientSession *s, uint16_t opcode, const char *payload){
    char user[USERNAME_MAX_LEN + 1];        // LOGOUT sẽ xóa username nên phải giữ lại
    memcpy(user, s->username, sizeof(user));
    s->last_status = ST_UNKNOWN_ERROR;
    s->log_room_id = -1;

    if(check_permission(s, opcode) != ST_OK)
        reply_status(s, opcode, ST_NOT_LOGGED_IN, "Not logged in");
    else if((opcode == OP_PRACTICE_REQ || opcode == OP_PRACTICE_SUBMIT) &&
            room_is_running_for(s->username))
        reply_status(s, opcode, ST_ROOM_BAD_STATE, "Exam in progress");
    else
        dispatch(s, opcode, payload);

    log_request(s->ip, s->username[0] ? s->username : user, opcode,
                s->log_room_id, s->last_status);
}

void handle_timer_tick(time_t now){
    static ExamNotice notices[MAX_ROOMS * MAX_ROOM_MEMBERS];    // Chỉ luồng timer dùng
    size_t count = room_tick(now, notices, sizeof(notices) / sizeof(notices[0]));
    for(size_t i = 0; i < count; i++){
        char payload[32];
        snprintf(payload, sizeof(payload), "%d|%d|%d|%d", ST_OK, notices[i].correct,
                 notices[i].total, notices[i].room_id);
        ssize_t sent = session_reply_by_username(notices[i].username, OP_EXAM_RESULT, payload);
        log_event("EXAM_RESULT", notices[i].room_id, notices[i].username,
                  sent < 0 ? "push=offline" : "push=sent");
    }
}
