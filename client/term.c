#include "term.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int is_terminal(int fd){
    const char *term = getenv("TERM");
    return isatty(fd) && !(term && strcmp(term, "dumb") == 0);
}

int term_color_enabled(void){
    static int enabled = -1;             /* -1: chưa kiểm tra */
    if(enabled < 0){
        const char *no_color = getenv("NO_COLOR");
        enabled = is_terminal(STDOUT_FILENO) && !(no_color && no_color[0]);
    }
    return enabled;
}

const char *term_c(const char *code){
    return term_color_enabled() ? code : "";
}

/* In một dòng: <màu><nhãn><nội dung><reset>\n */
static void print_line(const char *color, const char *label,
                       const char *fmt, va_list ap){
    printf("%s%s", term_c(color), label);
    vprintf(fmt, ap);
    printf("%s\n", term_c(TERM_RESET));
    fflush(stdout);
}

void term_title(const char *fmt, ...){
    printf("\n");
    va_list ap;
    va_start(ap, fmt);
    print_line(TERM_BOLD TERM_CYAN, "", fmt, ap);
    va_end(ap);
}

void term_error(const char *fmt, ...){
    va_list ap;
    va_start(ap, fmt);
    print_line(TERM_BOLD TERM_RED, "[LỖI] ", fmt, ap);
    va_end(ap);
}

void term_ok(const char *fmt, ...){
    va_list ap;
    va_start(ap, fmt);
    print_line(TERM_BOLD TERM_GREEN, "[OK] ", fmt, ap);
    va_end(ap);
}

void term_warn(const char *fmt, ...){
    va_list ap;
    va_start(ap, fmt);
    print_line(TERM_BOLD TERM_YELLOW, "[!] ", fmt, ap);
    va_end(ap);
}

void term_clear(void){
    if(!is_terminal(STDOUT_FILENO)) return;
    printf("\033[H\033[2J");
    fflush(stdout);
}

int term_pause(void){
    if(!is_terminal(STDIN_FILENO) || !is_terminal(STDOUT_FILENO)) return 0;
    printf("\n%sNhấn Enter để tiếp tục...%s", term_c(TERM_DIM), term_c(TERM_RESET));
    fflush(stdout);
    int c;
    while((c = getchar()) != '\n' && c != EOF) {}
    return c == EOF ? -2 : 0;
}
