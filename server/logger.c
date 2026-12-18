#include "logger.h"
#include "protocol.h"
#include <stdio.h>
#include <time.h>
#include <pthread.h>

static FILE *g_log_file = NULL;
static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;

int logger_init(const char *path){
    pthread_mutex_lock(&g_log_lock);
    if(g_log_file) fclose(g_log_file);
    g_log_file = fopen(path, "a");
    int ok = g_log_file != NULL;
    pthread_mutex_unlock(&g_log_lock);
    if(!ok) perror("[LOG] Khong mo duoc file log");
    return ok ? 0 : -1;
}

void logger_close(void){
    pthread_mutex_lock(&g_log_lock);
    if(g_log_file){
        fclose(g_log_file);
        g_log_file = NULL;
    }
    pthread_mutex_unlock(&g_log_lock);
}

const char *opcode_name(uint16_t opcode){
    switch(opcode){
        case OP_PING:            return "PING";
        case OP_PONG:            return "PONG";
        case OP_REGISTER:        return "REGISTER";
        case OP_LOGIN:           return "LOGIN";
        case OP_CREATE_ROOM:     return "CREATE_ROOM";
        case OP_LIST_ROOMS:      return "LIST_ROOMS";
        case OP_JOIN_ROOM:       return "JOIN_ROOM";
        case OP_START_EXAM:      return "START_EXAM";
        case OP_SUBMIT_EXAM:     return "SUBMIT_EXAM";
        case OP_PRACTICE_REQ:    return "PRACTICE_REQ";
        case OP_LOGOUT:          return "LOGOUT";
        case OP_PRACTICE_SUBMIT: return "PRACTICE_SUBMIT";
        case OP_VIEW_RESULT:     return "VIEW_RESULT";
        case OP_CHANGE_PASSWORD: return "CHANGE_PASSWORD";
        case OP_LEAVE_ROOM:      return "LEAVE_ROOM";
        case OP_RESUME_EXAM:     return "RESUME_EXAM";
        case OP_SAVE_ANSWERS:    return "SAVE_ANSWERS";
        case OP_LIST_SUBJECTS:   return "LIST_SUBJECTS";
        case OP_ROOM_CANCELLED:  return "ROOM_CANCELLED";
        case OP_EXAM_QUESTION:   return "EXAM_QUESTION";
        case OP_EXAM_RESULT:     return "EXAM_RESULT";
        case OP_ERROR:           return "ERROR";
        default:                 return "UNKNOWN";
    }
}

static void format_now(char *ts, size_t cap){
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    strftime(ts, cap, "%Y-%m-%d %H:%M:%S", &tm_now);
}

static void write_line(const char *line){
    pthread_mutex_lock(&g_log_lock);
    fputs(line, stdout);
    fflush(stdout);
    if(g_log_file){
        fputs(line, g_log_file);
        fflush(g_log_file);
    }
    pthread_mutex_unlock(&g_log_lock);
}

void log_request(const char *ip, const char *user, uint16_t opcode, int room_id,
                 int result){
    char ts[32];
    format_now(ts, sizeof(ts));

    char result_text[16];
    if(result < 0) snprintf(result_text, sizeof(result_text), "-");
    else           snprintf(result_text, sizeof(result_text), "%d", result);

    char room_text[24] = "";
    if(room_id > 0) snprintf(room_text, sizeof(room_text), " room=%d", room_id);

    char line[256];
    snprintf(line, sizeof(line), "[%s] ip=%s user=%s opcode=%u(%s)%s result=%s\n",
             ts,
             (ip && ip[0]) ? ip : "-",
             (user && user[0]) ? user : "-",
             (unsigned)opcode, opcode_name(opcode),
             room_text, result_text);
    write_line(line);
}

void log_event(const char *event, int room_id, const char *user, const char *detail){
    char ts[32];
    format_now(ts, sizeof(ts));

    char room_text[24] = "";
    if(room_id > 0) snprintf(room_text, sizeof(room_text), " room=%d", room_id);

    char line[256];
    snprintf(line, sizeof(line), "[%s] event=%s%s user=%s%s%s\n",
             ts, (event && event[0]) ? event : "-", room_text,
             (user && user[0]) ? user : "-",
             (detail && detail[0]) ? " " : "", detail ? detail : "");
    write_line(line);
}
