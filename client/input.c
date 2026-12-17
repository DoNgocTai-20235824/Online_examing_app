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
    if(!fgets(buf, (int)cap, stdin)) return INPUT_EOF;
    size_t len = strcspn(buf, "\r\n");
    if(buf[len] == '\0' && !feof(stdin)){
        // Không thấy '\n': dòng dài hơn bộ đệm, bỏ phần còn lại
        int c;
        while((c = getchar()) != '\n' && c != EOF) {}
        return INPUT_TOO_LONG;
    }
    buf[len] = '\0';
    return 0;
}

int input_password(const char *prompt, char *buf, size_t cap){
    struct termios saved, hidden;
    int is_tty = tcgetattr(STDIN_FILENO, &saved) == 0;
    if(is_tty){
        hidden = saved;
        hidden.c_lflag &= ~(tcflag_t)ECHO;
        tcsetattr(STDIN_FILENO, TCSANOW, &hidden);
    }
    int rc = input_line(prompt, buf, cap);
    if(is_tty){
        tcsetattr(STDIN_FILENO, TCSANOW, &saved);
        printf("\n");
    }
    return rc;
}

int input_int(const char *prompt, int min, int max, int default_value, int *out){
    for(int i = 0; i < MAX_ATTEMPTS; i++){
        char line[32];
        int rc = input_line(prompt, line, sizeof(line));
        if(rc == INPUT_EOF) return -1;
        char *s = trim(line);
        if(rc == 0 && s[0] == '\0' && default_value >= 0){
            *out = default_value;
            return 0;
        }
        if(rc == 0 && parse_int(s, min, max, out)) return 0;
        term_error("Hãy nhập một số từ %d đến %d.", min, max);
    }
    term_error("Nhập sai quá %d lần, quay về menu.", MAX_ATTEMPTS);
    return -1;
}
