#include "client_net.h"
#include "input.h"
#include "protocol.h"
#include "term.h"
#include "text.h"
#include "ui.h"
#include <signal.h>
#include <stdio.h>

int main(int argc, char *argv[]){
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    int port = DEFAULT_PORT;
    if(argc > 3 || (argc > 2 && !parse_int(argv[2], 1, 65535, &port))){
        fprintf(stderr, "Cách dùng: %s [địa chỉ IP] [cổng]\n", argv[0]);
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdin, NULL, _IONBF, 0);    // Menu dùng fgets(), màn hình thi dùng read():
                                        // không để fgets() đọc lấn sang dòng sau
    if(client_connect(host, port) < 0){
        term_error("Không kết nối được tới server %s:%d", host, port);
        return 1;
    }
    term_ok("Đã kết nối tới server %s:%d", host, port);

    term_session_begin();
    static int (*const user_screens[])(void) = {
        ui_practice, ui_create_room, ui_list_rooms, ui_join_room,
        ui_start_exam, ui_view_results, ui_logout, ui_resume_exam,
        ui_leave_room, ui_change_password
    };
    const int screen_count = (int)(sizeof(user_screens) / sizeof(user_screens[0]));
    char username[USERNAME_MAX_LEN + 1] = "";
    int logged_in = 0, rc = UI_OK;
    while(rc != UI_DISCONNECTED){
        int choice = ui_main_menu(logged_in ? username : NULL);
        if(choice == UI_DISCONNECTED){
            rc = UI_DISCONNECTED;
            break;
        }
        if(choice == 0 || choice == INPUT_EOF) break;
        if(!logged_in && choice == 1)      rc = ui_register();
        else if(!logged_in && choice == 2) rc = ui_login(username);
        else if(logged_in && choice >= 1 && choice <= screen_count) rc = user_screens[choice - 1]();
        else {
            term_error("Lựa chọn không hợp lệ, hãy nhập một số trong menu.");
            continue;
        }
        if(rc == UI_CHANGED) logged_in = !logged_in;
        if(rc == UI_DISCONNECTED) break;
        if(rc == UI_SUBMITTED && !term_interactive()) continue;
        term_pause();
        term_clear();
    }
    term_session_end();
    if(rc == UI_DISCONNECTED) term_error("Mất kết nối tới server.");
    client_disconnect();
    return rc == UI_DISCONNECTED;
}
