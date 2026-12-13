#include "result.h"
#include "room.h"
#include "status.h"
#include "db/db_query.h"
#include <stdio.h>
#include <string.h>

int result_format_room(int room_id, char *out, size_t cap, size_t *out_len){
    /* Chừa 32 byte cho dòng đầu "100|<n>\n" */
    enum { HEADER_CAP = 32 };
    if(room_id <= 0 || !out || cap <= HEADER_CAP || !out_len)
        return ST_BAD_REQUEST;
    out[0] = '\0';
    *out_len = 0;

    /* Kiểm tra trạng thái trên bản sao để không giữ g_lock khi đọc DB */
    Room room;
    if(room_get_snapshot(room_id, &room) != 1) return ST_ROOM_NOT_FOUND;
    if(room.state != ROOM_FINISHED)            return ST_ROOM_BAD_STATE;

    char *body = out + HEADER_CAP;
    size_t body_len = 0;
    int count = db_get_room_results(room_id, body, cap - HEADER_CAP, &body_len);
    if(count < 0) return ST_UNKNOWN_ERROR;

    char header[HEADER_CAP];
    int header_len = snprintf(header, sizeof(header), "%d|%d\n", ST_OK, count);
    if(header_len < 0 || header_len >= HEADER_CAP) return ST_UNKNOWN_ERROR;

    /* Dời phần thân lên sát sau dòng đầu */
    memmove(out + header_len, body, body_len);
    memcpy(out, header, (size_t)header_len);
    *out_len = (size_t)header_len + body_len;
    out[*out_len] = '\0';
    return ST_OK;
}
