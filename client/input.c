#include "input.h"
#include "term.h"
#include "text.h"
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define MAX_ATTEMPTS 3

int input_line(const char *prompt, char *buf, size_t cap){
    printf("%s", prompt);
    fflush(stdout);
    if(term_interactive()){
        int rc = term_read_line(buf, cap, 0);
        return rc < 0 ? INPUT_EOF : rc ? 0 : INPUT_TOO_LONG;
    }
    if(!fgets(buf, (int)cap, stdin)) return INPUT_EOF;
    size_t len = strcspn(buf, "\r\n");
    if(buf[len] == '\0' && !feof(stdin)){
        int c;
        while((c = getchar()) != '\n' && c != EOF) {}
        return INPUT_TOO_LONG;
    }
    buf[len] = '\0';
    return 0;
}

int input_password(const char *prompt, char *buf, size_t cap){
    if(!term_interactive()){
        struct termios saved, hidden;       // Màn hình bị chuyển hướng nhưng bàn phím vẫn có thể hiện chữ
        int is_tty = tcgetattr(STDIN_FILENO, &saved) == 0;
        if(is_tty){
            hidden = saved;
            hidden.c_lflag &= ~(tcflag_t)ECHO;
            tcsetattr(STDIN_FILENO, TCSANOW, &hidden);
        }
        int rc = input_line(prompt, buf, cap);
        if(is_tty) tcsetattr(STDIN_FILENO, TCSANOW, &saved);
        return rc;
    }
    printf("%s", prompt);
    fflush(stdout);
    int rc = term_read_line(buf, cap, 1);
    return rc < 0 ? INPUT_EOF : rc ? 0 : INPUT_TOO_LONG;
}

int input_int(const char *prompt, int min, int max, int default_value, int *out){
    for(int i = 0; i < MAX_ATTEMPTS; i++){
        char line[32];
        int rc = input_line(prompt, line, sizeof(line));
        if(rc == INPUT_EOF) return -1;
        char *s = trim(line);
        if(rc == 0 && s[0] == '\0' && default_value >= 0){
            *out = default_value;
            printf("Đã chọn mặc định: %d\n", default_value);
            return 0;
        }
        if(rc == 0 && parse_int(s, min, max, out)) return 0;
        term_error("Hãy nhập một số từ %d đến %d.", min, max);
    }
    term_error("Nhập sai quá %d lần, quay về menu.", MAX_ATTEMPTS);
    return -1;
}

int input_choice(const char *prompt, const char *const *items, int count, int *out){
    if(term_interactive()){
        *out = term_pick(prompt, items, count, NULL);
        if(*out < 0) return -1;
        printf("%s%s\n", prompt, items[*out]);
        return 0;
    }
    for(int i = 0; i < count; i++) printf("  %s\n", items[i]);
    return input_int(prompt, 0, count - 1, 0, out);
}
