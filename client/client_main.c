/**
 * @file    client_main.c
 * @brief   Điểm vào chương trình client: thiết lập kết nối và vòng lặp menu CLI.
 *
 * Cách dùng: ./client_app [host] [port]
 * Mặc định: host = 127.0.0.1, port = DEFAULT_PORT.
 *
 * Hai trạng thái menu:
 *   - Chưa đăng nhập: Đăng ký / Đăng nhập / Thoát
 *   - Đã đăng nhập : Luyện tập, phòng thi, ... / Đăng xuất / Thoát
 */
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include "protocol.h"
#include "client_net.h"
#include "ui.h"
#include "term.h"

int main(int argc, char *argv[]){
    const char *host = (argc > 1) ? argv[1] : "127.0.0.1";
    int port = DEFAULT_PORT;
    if(argc > 2){
        /* Cổng phải toàn chữ số và trong 1-65535 (atoi("abc") = 0 sẽ âm thầm sai) */
        char *end;
        long value = strtol(argv[2], &end, 10);
        if(argv[2][0] < '0' || argv[2][0] > '9' || *end != '\0' ||
           value < 1 || value > 65535){
            term_error("Cổng không hợp lệ: \"%s\" (phải là số 1-65535).", argv[2]);
            fprintf(stderr, "Cách dùng: %s [host] [port]\n", argv[0]);
            return 1;
        }
        port = (int)value;
    }

    /* Server tắt giữa chừng: ghi vào socket đã đóng sinh SIGPIPE làm client chết
       im lặng. Bỏ qua tín hiệu để send_msg trả lỗi -> in "Mất kết nối". */
    signal(SIGPIPE, SIG_IGN);

    /* Menu đọc bằng fgets() còn màn hình thi đọc bằng read() trên cùng STDIN.
       Tắt bộ đệm của stdio để fgets không đọc trước nhiều dòng (khi nhập từ
       file / pipe) làm màn hình thi bị mất dữ liệu nhập. */
    setvbuf(stdin, NULL, _IONBF, 0);

    int sockfd = client_connect(host, port);
    if(sockfd < 0){
        term_error("Không kết nối được tới server %s:%d", host, port);
        return 1;
    }
    term_ok("Đã kết nối tới server %s:%d", host, port);

    char username[UI_USERNAME_MAX + 1] = "";
    int logged_in = 0;
    int running = 1;
    int rc = 0;                         /* -1 = mất kết nối tới server */
    int clear_before_menu = 0;          /* Lần đầu không xóa để còn thấy dòng "Đã kết nối" */

    while(running && rc >= 0){
        /* Sau mỗi chức năng: chờ Enter để người dùng đọc xong kết quả, rồi xóa màn hình.
           Chạy bằng script (stdin/stdout không phải terminal) thì không chờ, không xóa. */
        if(clear_before_menu){
            if(term_pause() == -2) break;
            term_clear();
        }
        clear_before_menu = 1;

        if(!logged_in){
            /* ----- Menu khi chưa đăng nhập ----- */
            ui_print_guest_menu();
            switch(ui_read_choice()){
                case 1:
                    rc = ui_register_screen(sockfd);
                    break;
                case 2:
                    rc = ui_login_screen(sockfd, username);
                    if(rc == 1) logged_in = 1;
                    break;
                case 0:
                case -2:                /* EOF (Ctrl+D) được xử lý như lệnh thoát */
                    running = 0;
                    break;
                default:
                    term_error("Lựa chọn không hợp lệ, hãy nhập một số trong menu.");
                    clear_before_menu = 0;  /* In lại menu ngay dưới thông báo lỗi */
            }
        } else {
            /* ----- Menu khi đã đăng nhập ----- */
            ui_print_user_menu(username);
            int choice = ui_read_choice();
            switch(choice){
                case 1:
                    rc = ui_practice_screen(sockfd);
                    break;
                case 2:
                    rc = ui_create_room(sockfd);
                    break;
                case 3:
                    rc = ui_list_rooms(sockfd);
                    break;
                case 4:
                    rc = ui_join_room(sockfd);
                    break;
                case 5:
                    rc = ui_start_exam(sockfd);
                    break;
                case 6:
                    rc = ui_view_results(sockfd);
                    break;
                case 7:
                    rc = ui_logout(sockfd);
                    if(rc == 1) logged_in = 0;   /* Quay về menu Đăng ký / Đăng nhập */
                    break;
                case 0:
                case -2:
                    running = 0;
                    break;
                default:
                    term_error("Lựa chọn không hợp lệ, hãy nhập một số trong menu.");
                    clear_before_menu = 0;  /* In lại menu ngay dưới thông báo lỗi */
            }
        }
    }

    if(rc < 0) printf("\nMất kết nối tới server.\n");
    client_disconnect(sockfd);
    printf("Đã ngắt kết nối. Tạm biệt!\n");
    return rc < 0 ? 1 : 0;
}
