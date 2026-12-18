#include "term.h"
#include "text.h"
#include <ctype.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

static int g_viewed;        // Người dùng vừa nhấn Enter ở trang xem dài nên không cần dừng thêm lần nữa

static int is_terminal(int fd){
    const char *term = getenv("TERM");
    return isatty(fd) && !(term && strcmp(term, "dumb") == 0);
}

int term_color_enabled(void){
    static int enabled = -1;
    if(enabled < 0){
        const char *no_color = getenv("NO_COLOR");
        enabled = is_terminal(STDOUT_FILENO) && !(no_color && no_color[0]);
    }
    return enabled;
}

const char *term_c(const char *code){
    return term_color_enabled() ? code : "";
}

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
    // Không dùng ESC[2J: terminal của VS Code đẩy nội dung bị xóa vào vùng cuộn, làm màn hình trôi lên
    printf("\033[H\033[J");
    g_viewed = 0;
    fflush(stdout);
}

int term_interactive(void){
    return is_terminal(STDIN_FILENO) && is_terminal(STDOUT_FILENO);
}

#define MAX_LINES 100
#define MAX_ROWS  400

typedef struct {
    LineKind    kind;
    const char *style;
    size_t      start, len;         // Vị trí trong g_text
    int         input;              // Đầu dòng là ô hiện phím vừa gõ
} Line;

static char   g_text[32 * 1024];
static size_t g_text_len;
static Line   g_lines[MAX_LINES], g_rows[MAX_ROWS];
static int    g_line_count;
static char   g_last[64 * 1024];    // Khung vừa vẽ, giống hệt thì không vẽ lại để khỏi nháy
static size_t g_last_len;
static int    g_scroll;
static char   g_input[8];

static struct termios g_saved;
static int g_last_height, g_last_width;
static volatile sig_atomic_t g_raw, g_screen, g_session;

/* Màn hình phụ: khi xong, nội dung cũ của terminal hiện lại như trước */
#define SCREEN_OPEN  "\033[?1049h\033[?25l\033[?7l"
#define WHEEL_OFF    "\033[?1000l\033[?1006l"
#define SCREEN_CLOSE WHEEL_OFF "\033[?7h\033[?25h\033[?1049l"

static void on_kill(int signo){
    if(g_raw){
        tcsetattr(STDIN_FILENO, TCSANOW, &g_saved);
        const char *restore = g_screen || g_session ? SCREEN_CLOSE : "\033[?25h\n";
        if(write(STDOUT_FILENO, restore, strlen(restore)) < 0) {}
    }
    signal(signo, SIG_DFL);
    raise(signo);
}

static void keys_begin(void){
    struct termios raw;
    if(g_raw || tcgetattr(STDIN_FILENO, &g_saved) != 0) return;
    g_raw = 1;
    signal(SIGINT, on_kill);
    signal(SIGTERM, on_kill);
    signal(SIGHUP, on_kill);
    raw = g_saved;
    raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    raw.c_cc[VSUSP] = _POSIX_VDISABLE;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
}

static void keys_end(void){
    if(!g_raw || g_session) return;
    tcsetattr(STDIN_FILENO, TCSANOW, &g_saved);
    g_raw = 0;
}

void term_raw_begin(void){
    keys_begin();
    g_screen = 1;
    g_last_len = 0;
    g_scroll = 0;
    printf(g_session ? "\033[?25l\033[?7l" : SCREEN_OPEN);
    fflush(stdout);
}

void term_raw_end(void){
    if(!g_screen) return;
    printf(g_session ? WHEEL_OFF "\033[?7h\033[?25h\033[H\033[J" : SCREEN_CLOSE);
    fflush(stdout);
    g_screen = 0;
    keys_end();
}

void term_ignore_wheel(void){
    printf("\033[?1000h\033[?1006h");     // Chuột gửi mã riêng, term_read_key() bỏ qua mã đó
    fflush(stdout);
}

void term_session_begin(void){
    if(!term_interactive()) return;
    keys_begin();
    g_session = g_raw;
    if(g_session) printf("\033[?1049h\033[H\033[J");
    fflush(stdout);
}

void term_session_end(void){
    if(!g_session) return;
    printf(SCREEN_CLOSE);
    fflush(stdout);
    g_session = 0;
    keys_end();
}

static int read_byte(int timeout_ms){
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(STDIN_FILENO, &readable);
    struct timeval t = { .tv_sec = timeout_ms / 1000, .tv_usec = timeout_ms % 1000 * 1000 };
    if(select(STDIN_FILENO + 1, &readable, NULL, NULL, &t) <= 0) return KEY_NONE;
    unsigned char c;
    return read(STDIN_FILENO, &c, 1) == 1 ? c : KEY_EOF;
}

int term_read_key(int timeout_ms){
    int c = read_byte(timeout_ms);
    if(c == 4) return KEY_EOF;                  // Ctrl+D
    if(c == 127 || c == 8) return KEY_DELETE;
    if(c == '\r') return '\n';
    if(c != 27) return c;

    // Phím mũi tên gửi ba byte: ESC [ A (hoặc ESC O A)
    c = read_byte(50);
    if(c != '[' && c != 'O') return KEY_NONE;
    c = read_byte(50);
    switch(c){
        case 'A': return KEY_UP;
        case 'B': return KEY_DOWN;
        case 'C': return KEY_RIGHT;
        case 'D': return KEY_LEFT;
    }
    int key = c == '3' ? KEY_DELETE : KEY_NONE;
    while(c > 0 && !isalpha(c) && c != '~') c = read_byte(50);      // Bỏ phần còn lại của phím lạ
    return key;
}

void term_frame_begin(void){
    g_line_count = 0;
    g_text_len = 0;
}

void term_frame_line(LineKind kind, const char *style, const char *fmt, ...){
    size_t room = sizeof(g_text) - g_text_len;
    if(g_line_count == MAX_LINES || room < 2) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(g_text + g_text_len, room, fmt, ap);
    va_end(ap);
    size_t len = n < 0 ? 0 : (size_t)n < room ? (size_t)n : room - 1;
    g_lines[g_line_count++] = (Line){ kind, style, g_text_len, len, 0 };
    g_text_len += len;
}

void term_frame_input(const char *typed, const char *hint){
    int before = g_line_count;
    snprintf(g_input, sizeof(g_input), "%s", typed);
    term_frame_line(LINE_HINT, term_c(TERM_DIM), "%s", typed[0] ? " " : hint);
    if(g_line_count > before) g_lines[before].input = 1;
}

/* Độ dài phần đầu của dòng vừa width cột, ưu tiên ngắt ở dấu cách */
static size_t fit_width(const char *text, size_t len, int width){
    size_t space = 0;
    int shown = 0;
    for(size_t i = 0; i < len; i++){
        unsigned char c = (unsigned char)text[i];
        if(c == 27){                                                    // Mã màu ESC[...m không chiếm chỗ
            while(i + 1 < len && text[i] != 'm') i++;
            continue;
        }
        if((c & 0xC0) == 0x80) continue;                                // Byte sau của ký tự UTF-8
        if((c == 0xCC || (c == 0xCD && (unsigned char)text[i + 1] < 0xB0))) continue;  // Dấu tổ hợp
        if(shown == width) return space > 0 ? space : i;
        shown++;
        if(c == ' ' && shown > width / 2) space = i + 1;
    }
    return len;
}

/* Ngắt các dòng có kind <= max_kind thành g_rows. @return Số hàng */
static int layout(LineKind max_kind, int width, int *focus){
    int count = 0;
    *focus = 0;
    for(int i = 0; i < g_line_count; i++){
        Line rest = g_lines[i];
        if(rest.kind > max_kind) continue;
        if(rest.kind == LINE_FOCUS) *focus = count;
        do {
            if(count == MAX_ROWS) return count;
            size_t part = fit_width(g_text + rest.start, rest.len, width);
            g_rows[count] = rest;
            g_rows[count++].len = part;
            rest.input = 0;
            rest.start += part;
            rest.len -= part;
        } while(rest.len > 0);
    }
    return count;
}

static void terminal_size(int *height, int *width){
    struct winsize size;
    *height = 24;
    *width = 80;
    if(ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_row > 0 && size.ws_col > 0){
        *height = size.ws_row;
        *width = size.ws_col;
    }
}

int term_width(void){
    int height, width;
    terminal_size(&height, &width);
    return term_interactive() ? width : 200;
}

int term_text_rows(const char *text){
    int height, width, rows = 0;
    size_t len = strlen(text);
    terminal_size(&height, &width);
    do {
        size_t part = fit_width(text, len, width);
        text += part;
        len -= part;
        rows++;
    } while(len > 0);
    return rows;
}

void term_frame_rule(void){
    char rule[60 * 3 + 1];
    int height, width;
    size_t len = 0;
    terminal_size(&height, &width);
    for(int i = 0; i < width && i < 60; i++) text_append(rule, sizeof(rule), &len, "─");
    term_frame_line(LINE_SPACER, term_c(TERM_DIM), "%s", rule);
}

void term_frame_end(void){
    int height, width, focus, count;
    terminal_size(&height, &width);
    if(height != g_last_height || width != g_last_width) g_last_len = 0;    // Đổi cỡ cửa sổ thì vẽ lại
    g_last_height = height;
    g_last_width = width;
    LineKind kind = LINE_SPACER;
    while((count = layout(kind, width, &focus)) > height && kind > LINE_FOCUS) kind--;

    // Vẫn không đủ chỗ: giữ dòng đầu, phần dưới trượt vừa đủ để thấy dòng đang chọn
    int body = height > 1 ? height - 1 : 1;
    if(count <= height) g_scroll = 0;
    else {
        if(g_scroll > count - 1 - body) g_scroll = count - 1 - body;
        if(focus - 1 < g_scroll)         g_scroll = focus > 0 ? focus - 1 : 0;
        if(focus - 1 >= g_scroll + body) g_scroll = focus - body;
    }

    static char frame[sizeof(g_last)];
    size_t len = 0;
    int input_row = 0;
    text_append(frame, sizeof(frame), &len, "\033[H");
    for(int y = 0; y < height && y < count; y++){
        const Line *row = &g_rows[y == 0 ? 0 : y + g_scroll];
        if(row->input) input_row = y + 1;
        text_append(frame, sizeof(frame), &len, "%s%s%.*s%s\033[K", y ? "\r\n" : "", row->style,
                    (int)row->len, g_text + row->start, TERM_RESET);
    }
    text_append(frame, sizeof(frame), &len, "\033[J");
    // Con trỏ phải nằm ở ô nhập: terminal và bộ gõ tiếng Việt có thể tự hiện phím vừa gõ tại con trỏ
    if(input_row) text_append(frame, sizeof(frame), &len, "\033[%d;1H%s%s%s\033[?25h", input_row,
                              term_c(TERM_BOLD), g_input, term_c(TERM_RESET));
    else          text_append(frame, sizeof(frame), &len, "\033[?25l");
    if(len == g_last_len && memcmp(frame, g_last, len) == 0) return;
    memcpy(g_last, frame, len);
    g_last_len = len;
    fwrite(frame, 1, len, stdout);
    fflush(stdout);
}

/* Gõ 1 rồi 0 thì tới dòng 10; không có dòng đó thì hiểu là bắt đầu số mới */
static int jump_to_number(const char *const *items, int count, int digit, int *typed, int *selected){
    for(int pass = 0; pass < 2; pass++){
        int wanted = pass == 0 ? *typed * 10 + digit : digit;
        for(int i = 0; i < count; i++)
            if(atoi(items[i]) == wanted){
                *typed = wanted;
                *selected = i;
                return 1;
            }
    }
    return 0;
}

int term_pick(const char *title, const char *const *items, int count,
              int (*idle)(char *notice, size_t cap)){
    char notice[NOTICE_LEN] = "", shown[8] = "";
    int typed = 0, selected = 0, result;
    term_raw_begin();
    for(;;){
        if(idle && idle(notice, sizeof(notice)) < 0){
            result = PICK_STOPPED;
            break;
        }
        term_frame_begin();
        term_frame_line(LINE_KEEP, term_c(TERM_BOLD TERM_CYAN), "%s", title);
        if(notice[0]) term_frame_line(LINE_KEEP, term_c(TERM_BOLD TERM_GREEN), "%s", notice);
        term_frame_line(LINE_SPACER, "", " ");
        for(int i = 0; i < count; i++)
            term_frame_line(i == selected ? LINE_FOCUS : LINE_KEEP, i == selected ? TERM_REVERSE : "",
                            "%s %s ", i == selected ? " >" : "  ", items[i]);
        term_frame_line(LINE_SPACER, "", " ");
        term_frame_input(shown, "Gõ số hoặc ↑ ↓ để chọn, rồi Enter");
        term_frame_end();

        int key = term_read_key(200);
        if(key == KEY_EOF || key == '\n'){
            result = key == '\n' ? selected : PICK_EOF;
            break;
        }
        if(key == KEY_UP)        selected = (selected + count - 1) % count;
        else if(key == KEY_DOWN) selected = (selected + 1) % count;
        if(key >= '0' && key <= '9'){
            if(jump_to_number(items, count, key - '0', &typed, &selected))
                snprintf(shown, sizeof(shown), "%d", typed);
        }
        else if(key != KEY_NONE){
            typed = 0;
            shown[0] = '\0';
        }
    }
    term_raw_end();
    return result;
}

#define MAX_VIEW_ROWS 4000

/* Tách text thành các hàng vừa width cột. @return Số hàng */
static int split_rows(const char *text, int width, Line *rows, int max){
    int count = 0;
    for(const char *at = text; *at && count < max; ){
        size_t len = strcspn(at, "\n"), part = fit_width(at, len, width);
        rows[count++] = (Line){ LINE_KEEP, "", (size_t)(at - text), part, 0 };
        at += part;
        if(part == len && *at == '\n') at++;
    }
    return count;
}

void term_show(const char *title, const char *text){
    static Line rows[MAX_VIEW_ROWS];
    int height, width, top = 0, count;
    terminal_size(&height, &width);
    // Chừa chỗ cho tiêu đề và dòng nhập hoặc dòng "Nhấn Enter" phía dưới
    if(!g_session || split_rows(text, width, rows, MAX_VIEW_ROWS) + 6 <= height){
        term_title("%s", title);
        fputs(text, stdout);
        fflush(stdout);
        return;
    }
    printf("\033[?25l\033[?7l");
    for(;;){
        terminal_size(&height, &width);
        count = split_rows(text, width, rows, MAX_VIEW_ROWS);
        int body = height > 3 ? height - 2 : 1;
        if(top > count - body) top = count - body;
        if(top < 0) top = 0;
        printf("\033[H%s%s%s\033[K", term_c(TERM_BOLD TERM_CYAN), title, term_c(TERM_RESET));
        for(int i = top; i < count && i < top + body; i++)
            printf("\r\n%.*s%s\033[K", (int)rows[i].len, text + rows[i].start, term_c(TERM_RESET));
        printf("\r\n\033[J%s↑ ↓ xem thêm, Enter đi tiếp%s", term_c(TERM_DIM), term_c(TERM_RESET));
        fflush(stdout);

        int key = term_read_key(1000);
        if(key == '\n' || key == KEY_EOF) break;
        if(key == KEY_UP)   top--;
        if(key == KEY_DOWN) top++;
        if(key == ' ')      top += body;
    }
    printf("\r\033[J\033[?7h\033[?25h");
    fflush(stdout);
    g_viewed = 1;
}

int term_read_line(char *buf, size_t cap, int hidden){
    char line[256];
    size_t len = 0;
    int key;
    keys_begin();
    g_viewed = 0;
    printf("\0337");                        // Nhớ vị trí bắt đầu nhập để vẽ lại khi xóa
    fflush(stdout);
    while((key = term_read_key(1000)) != '\n' && key != KEY_EOF){
        if(key == KEY_DELETE && len > 0){
            while(len > 1 && ((unsigned char)line[len - 1] & 0xC0) == 0x80) len--;
            len--;
            if(!hidden) printf("\0338\033[J%.*s", (int)len, line);
        }
        else if(key >= ' ' && key < 256 && len < sizeof(line)){
            line[len++] = (char)key;
            if(!hidden) putchar(key);
        }
        fflush(stdout);
    }
    keys_end();
    printf("\n");
    fflush(stdout);
    size_t kept = len < cap ? len : cap - 1;
    memcpy(buf, line, kept);
    buf[kept] = '\0';
    if(key == KEY_EOF) return -1;
    return len + 1 < cap ? 1 : 0;
}

void term_pause(void){
    if(!term_interactive()) return;
    if(g_viewed){
        g_viewed = 0;
        return;
    }
    keys_begin();
    // Không hiện con trỏ và phím gõ để người dùng không tưởng là phải nhập gì ở đây
    printf("\n%sNhấn Enter để tiếp tục%s\033[?25l", term_c(TERM_DIM), term_c(TERM_RESET));
    fflush(stdout);
    int key;
    while((key = term_read_key(1000)) != '\n' && key != KEY_EOF) {}
    keys_end();
    printf("\033[?25h\n");
    fflush(stdout);
}
