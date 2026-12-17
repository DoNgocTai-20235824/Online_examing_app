#include "text.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

int parse_int(const char *text, int min, int max, int *out){
    if(!text || !text[0]) return 0;
    long value = 0;
    for(; *text; text++){
        if(!isdigit((unsigned char)*text)) return 0;
        value = value * 10 + (*text - '0');
        if(value > max) return 0;           // Dừng sớm để không tràn số
    }
    if(value < min) return 0;
    *out = (int)value;
    return 1;
}

char *trim(char *s){
    while(*s == ' ' || *s == '\t') s++;
    size_t len = strlen(s);
    while(len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) s[--len] = '\0';
    return s;
}

int split_fields(char *line, char **fields, int count){
    for(int i = 0; i < count - 1; i++){
        fields[i] = line;
        char *sep = strchr(line, '|');
        if(!sep) return 0;
        *sep = '\0';
        line = sep + 1;
    }
    fields[count - 1] = line;
    return strchr(line, '|') == NULL;
}

int text_append(char *buf, size_t cap, size_t *len, const char *fmt, ...){
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *len, cap - *len, fmt, ap);
    va_end(ap);
    if(n < 0 || (size_t)n >= cap - *len){
        buf[*len] = '\0';                   // Bỏ phần bị cắt dở
        return 0;
    }
    *len += (size_t)n;
    return 1;
}

int valid_username(const char *s){
    size_t len = strlen(s);
    if(len < USERNAME_MIN_LEN || len > USERNAME_MAX_LEN) return 0;
    for(; *s; s++)
        if(!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
             (*s >= '0' && *s <= '9') || *s == '_' || *s == '.' || *s == '-'))
            return 0;
    return 1;
}

/* Dài 1..max byte, không có ký tự điều khiển và ký tự forbidden */
static int printable_text(const char *s, size_t max, char forbidden){
    size_t len = strlen(s);
    if(len == 0 || len > max) return 0;
    for(; *s; s++)
        if((unsigned char)*s < 32 || *s == 127 || (forbidden && *s == forbidden)) return 0;
    return 1;
}

int valid_password(const char *s){
    return printable_text(s, PASSWORD_MAX_LEN, '\0');
}

int valid_room_name(const char *s){
    return printable_text(s, ROOM_NAME_MAX, '|');
}
