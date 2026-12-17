# Ứng dụng thi trắc nghiệm trực tuyến

Bài tập lớn môn Thực hành Lập trình mạng (IT4062), nhóm Lê Thị Thu Hằng, Đỗ Ngọc Tài.

Ứng dụng client/server viết bằng C trên Linux, giao tiếp qua TCP bằng giao thức tự thiết kế.
Giao diện dòng lệnh, dữ liệu lưu bằng SQLite.

## Chạy chương trình

Cần `gcc`, `make` và thư viện SQLite (`sudo apt install build-essential libsqlite3-dev`).

```sh
make                          # biên dịch
./server_app                  # terminal 1: server, cổng mặc định 9000
./client_app                  # terminal 2, 3...: mỗi terminal là một người dùng
```

Tham số: `./server_app [cổng [số giây im lặng tối đa]]`, `./client_app [địa chỉ IP] [cổng]`.
Phải chạy server ở thư mục gốc của dự án. Dừng server bằng Ctrl+C. Log nằm trong `server.log`.

Kịch bản demo một kỳ thi:

1. Hai client cùng đăng ký và đăng nhập (mục 1, 2).
2. Client A tạo phòng (mục 2), client B vào phòng theo mã (mục 4) và chờ.
3. Client A bắt đầu thi (mục 5), cả hai nhận cùng một đề.
4. Mỗi người làm bài rồi gõ `s` để nộp sớm, hoặc để hết giờ.
5. Phòng kết thúc, bất kỳ ai cũng xem được kết quả (mục 6).

## Tiêu chí chấm điểm và nơi cài đặt

| Tiêu chí | Điểm | File chính |
|---|---|---|
| Xử lý truyền dòng | 1 | `common/framing.c`, `common/message.c` |
| Cơ chế vào/ra socket trên server | 2 | `server/server_main.c` |
| Đăng ký và quản lý tài khoản | 2 | `server/account.c`, `server/db/` |
| Đăng nhập và quản lý phiên | 2 | `server/account.c`, `server/session.c` |
| Kiểm soát quyền truy cập | 1 | `check_permission()` trong `server/session.c`; quyền chủ phòng, thành viên trong `server/room.c` |
| Tham gia chế độ luyện tập | 1 | `server/practice.c`, `client/ui_practice.c` |
| Tạo phòng thi | 2 | `room_create()` trong `server/room.c` |
| Xem danh sách phòng thi | 1 | `room_format_list()` trong `server/room.c` |
| Tham gia vào phòng thi | 2 | `room_join()` trong `server/room.c` |
| Bắt đầu bài thi | 1 | `room_start_exam()` trong `server/room.c` |
| Nộp bài | 3 | `room_submit_exam()`, `room_tick()` trong `server/room.c`; chấm điểm ở `server/exam.c` |
| Xem kết quả thi của các phòng | 1 | `handle_view_result()` trong `server/handlers.c` |
| Ghi log hoạt động | 1 | `server/logger.c` |

## Cấu trúc

```
common/    dùng chung: giao thức, đọc/ghi trọn gói, xử lý chuỗi
server/    server_main.c  socket, luồng client, luồng timer, tắt server
           handlers.c     kiểm tra quyền, gọi đúng chức năng, ghi log
           account.c  practice.c  room.c  exam.c  session.c  logger.c
           db/            kết nối SQLite, truy vấn, băm mật khẩu
client/    client_main.c  vòng lặp menu
           client_net.c   luồng nhận, luồng PING, gửi yêu cầu
           ui*.c  exam_ui.c  input.c  term.c    các màn hình
database/  schema.sql, seed.sql (60 câu hỏi)
tests/     unit test, load test, đo độ phủ
```

**Server** dùng một luồng cho mỗi client. Luồng chính chờ kết nối bằng `poll()` và `accept()`;
luồng timer mỗi giây thu bài các phòng hết giờ. Dữ liệu dùng chung được bảo vệ bằng mutex, luôn
khóa theo thứ tự khóa phòng rồi đến khóa CSDL, và chỉ gửi socket sau khi đã nhả khóa phòng.

**Client** có luồng nhận riêng để server chủ động gửi được đề thi và kết quả bất cứ lúc nào.
Màn hình làm bài dùng `select()` để vừa chờ bàn phím vừa đếm giờ.

## Giao thức

Mỗi thông điệp gồm header 6 byte (big-endian) và payload dạng văn bản UTF-8:

```
+----------------------+----------------+------------------------+
| độ dài payload (4 B) | mã lệnh (2 B)  | payload                |
+----------------------+----------------+------------------------+
```

Server trả lời bằng cùng mã lệnh, payload mở đầu bằng mã trạng thái.

| Mã | Lệnh | Client gửi | Server trả lời khi thành công |
|---|---|---|---|
| 1 | REGISTER | `username\|password` | `100\|Register OK` |
| 2 | LOGIN | `username\|password` | `100\|Login OK` |
| 9 | LOGOUT | | `100\|Bye` |
| 8 | PRACTICE_REQ | `số câu\|all/easy/medium/hard` | đề thi |
| 10 | PRACTICE_SUBMIT | `AB-D` (`-`: bỏ trống) | `100\|đúng\|tổng\|đáp án` |
| 3 | CREATE_ROOM | `tên\|số câu\|số giây` | `100\|Room created\|mã phòng` |
| 4 | LIST_ROOMS | | `100\|số phòng` rồi mỗi dòng `mã\|tên\|chủ phòng\|số người\|trạng thái` |
| 5 | JOIN_ROOM | `mã phòng` | `100\|Joined room` |
| 6 | START_EXAM | | `100\|Exam started` |
| 7 | SUBMIT_EXAM | `AB-D` | `100\|đúng\|tổng` |
| 11 | VIEW_RESULT | `mã phòng` | `100\|số người` rồi mỗi dòng `tên\|đúng\|tổng\|thời điểm nộp` |
| 20 | EXAM_QUESTION | (server chủ động gửi) | đề thi, khi chủ phòng bắt đầu |
| 21 | EXAM_RESULT | (server chủ động gửi) | `100\|đúng\|tổng`, khi hết giờ |
| 99 | ERROR | | mã lệnh không tồn tại |
| 100 | PING | | mã 101 (PONG), giữ kết nối |

Đề thi: `100|số câu|số giây`, rồi mỗi dòng `id|nội dung|A|B|C|D`. Đáp án đúng không bao giờ được
gửi trước khi nộp bài.

Mã trạng thái: 100 thành công, 200 dữ liệu sai, 201 trùng tên, 202 sai tài khoản, 203 đang đăng nhập
nơi khác, 204 chưa đăng nhập, 205 không có quyền, 206 không có phòng, 207 phòng sai trạng thái,
208 không nhận bài nộp, 209 không đủ câu hỏi, 999 lỗi server.

## Kiểm thử

```sh
make test                             # toàn bộ unit test
make coverage                         # unit test + độ phủ, báo lỗi nếu không vượt 90%
make loadtest CLIENTS=500 ROOMS=10    # kiểm thử chịu tải (mặc định 200 client, 4 phòng)
```

`make coverage` mất khoảng 2 phút vì có bài chờ hết giờ thi thật (một phòng 30 giây). Kết quả đo
bằng `gcov` ngày 18/12/2026: **98,9%** số dòng lệnh của cả server, client và phần dùng chung.

Load test chạy server thật, cho mọi client cùng lúc đăng ký, đăng nhập, vào phòng, nhận đề 50 câu,
nộp bài và xem kết quả. Bài test đạt khi không có yêu cầu nào lỗi, mỗi phòng đủ kết quả và server
tắt bình thường sau đó. Kết quả với 999 client và 20 phòng, client và server trên cùng một máy:

| Giai đoạn | Trung bình | p95 | Lớn nhất |
|---|---|---|---|
| Đăng ký | 188 ms | 330 ms | 355 ms |
| Đăng nhập | 63 ms | 142 ms | 172 ms |
| Vào phòng | 6 ms | 31 ms | 39 ms |
| Nhận đề thi | 9 ms | 17 ms | 20 ms |
| Nộp bài | 162 ms | 368 ms | 405 ms |
| Xem kết quả | 362 ms | 689 ms | 727 ms |

Không có yêu cầu nào lỗi.

## Hạn chế

- Mật khẩu được băm SHA-256 khi lưu nhưng chưa thêm salt, và truyền trên mạng chưa mã hóa.
- Khởi động lại server thì phòng chưa bắt đầu hoặc đang thi bị hủy; tài khoản và kết quả vẫn còn.
- Mất kết nối giữa giờ thi mà chưa nộp bài thì được 0 điểm.
