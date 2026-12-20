# Ứng dụng thi trắc nghiệm trực tuyến

Bài tập lớn môn Thực hành Lập trình mạng (IT4062). Nhóm: Lê Thị Thu Hằng, Đỗ Ngọc Tài.

Ứng dụng client/server viết bằng C trên Linux, giao tiếp qua TCP, lưu dữ liệu bằng SQLite.

## Chạy chương trình

```sh
sudo apt install build-essential libsqlite3-dev
make
./server_app                  # terminal 1
./client_app                  # mỗi người dùng một terminal
```

Cổng mặc định là 9000. Chạy với cổng hoặc máy khác: `./server_app 9001`, `./client_app 192.168.1.5 9001`.
Server tự tạo CSDL `database/exam.db` trong lần chạy đầu và ghi nhật ký vào `server.log`.

## Chức năng

| Tiêu chí | Điểm | Cài đặt |
|---|---:|---|
| Xử lý truyền dòng | 1 | `common/framing.c`, `common/message.c` |
| Vào/ra socket trên server | 2 | `server/server_main.c` |
| Đăng ký và quản lý tài khoản | 2 | `server/account.c`, `server/db/` |
| Đăng nhập và quản lý phiên | 2 | `server/account.c`, `server/session.c` |
| Kiểm soát quyền truy cập | 1 | `check_permission()` trong `server/session.c`, `server/room.c` |
| Chế độ luyện tập | 1 | `server/practice.c` |
| Tạo phòng thi | 2 | `room_create()` trong `server/room.c` |
| Xem danh sách phòng thi | 1 | `room_format_list()` trong `server/room.c` |
| Tham gia phòng thi | 2 | `room_join()` trong `server/room.c` |
| Bắt đầu bài thi | 1 | `room_start_exam()` trong `server/room.c` |
| Nộp bài | 3 | `room_submit_exam()`, `room_tick()` trong `server/room.c` |
| Xem kết quả thi | 1 | `handle_view_result()` trong `server/handlers.c` |
| Ghi log hoạt động | 1 | `server/logger.c` |

- **Luyện tập:** chọn môn, số câu và độ khó. Nộp xong xem ngay số câu đúng và đáp án.
- **Thi theo phòng:** chủ phòng đặt môn, số câu , thời gian  và quyết định lúc bắt đầu.
  Cả phòng nhận cùng một đề. Chỉ vào được phòng chưa bắt đầu.
- Sau khi **nộp bài sớm**, client tự quay về menu. Khi hết giờ, server thu các bài chưa nộp và gửi điểm
  cho từng người. Điểm tự hiện trên menu, không cần nhấn Enter. Nếu đang thi ở phòng khác,
  client giữ thông báo đến khi bạn quay lại menu.
- **Mất kết nối khi đang thi:** đăng nhập lại và chọn mục 8 để làm tiếp, giờ thi không được cộng thêm.
  Nếu phiên cũ chưa đóng, phiên mới sẽ thay phiên cũ nên không phải chờ.
- **Server dừng giữa giờ thi:** khi chạy lại, phòng đang thi được chuyển sang "Đã kết thúc" để xem điểm
  của những người đã nộp. Bài chưa nộp không được khôi phục.
- **Server dừng khi phòng chưa bắt đầu:** khi chạy lại, phòng vẫn ở trạng thái "Chưa bắt đầu" và chủ phòng
  vẫn giữ chỗ. Những người khác cần vào lại phòng. Mỗi chủ phòng chỉ giữ lại phòng chờ mới nhất.

## Thiết kế

```
common/    giao thức, đọc/ghi trọn thông điệp, xử lý chuỗi
server/    xử lý kết nối, tài khoản, phiên, phòng thi, luyện tập, log, db/ (SQLite)
client/    kết nối tới server và các màn hình
database/  cấu trúc bảng và câu hỏi
tests/     unit test, kiểm thử tích hợp, load test
```

- **Server:** luồng chính chờ kết nối bằng `poll()`, mỗi client có một luồng riêng, thêm một luồng kiểm tra
  hết giờ mỗi giây. Dữ liệu dùng chung được bảo vệ bằng mutex.
- **Client:** một luồng riêng luôn nhận dữ liệu, nhờ đó server gửi được đề thi và kết quả bất cứ lúc nào.

### Giao thức

TCP truyền dòng byte không có ranh giới, nên mỗi thông điệp có header 6 byte (big-endian) cho biết độ dài:

```
| độ dài payload (4 byte) | mã lệnh (2 byte) | payload văn bản UTF-8 |
```

Các trường cách nhau bằng `|`. Server trả lời bằng cùng mã lệnh, payload bắt đầu bằng mã trạng thái.

| Mã | Lệnh | Client gửi | Server trả lời |
|---:|---|---|---|
| 1 | REGISTER | `tên\|mật khẩu` | `100\|Register OK` |
| 2 | LOGIN | `tên\|mật khẩu` | `100\|Login OK` |
| 3 | CREATE_ROOM | `tên\|số câu\|số giây\|mã môn` | `100\|Room created\|mã phòng` |
| 4 | LIST_ROOMS | | danh sách phòng và trạng thái |
| 5 | JOIN_ROOM | `mã phòng` | `100\|Joined room` |
| 6 | START_EXAM | | `100\|Exam started` |
| 7 | SUBMIT_EXAM | `AB-D` (`-` là bỏ trống) | `100\|Submitted` |
| 8 | PRACTICE_REQ | `số câu\|độ khó\|mã môn` | đề luyện tập |
| 9 | LOGOUT | | `100\|Bye` |
| 10 | PRACTICE_SUBMIT | `AB-D` | `100\|đúng\|tổng\|đáp án` |
| 11 | VIEW_RESULT | `mã phòng` | bảng điểm của phòng |
| 12 | CHANGE_PASSWORD | mật khẩu cũ, xuống dòng, mật khẩu mới | `100\|Password changed` |
| 13 | LEAVE_ROOM | | rời phòng, hoặc hủy phòng nếu là chủ phòng |
| 14 | RESUME_EXAM | | `100\|số câu\|giây còn lại\|mã phòng\|bản nháp` rồi các dòng câu hỏi |
| 15 | SAVE_ANSWERS | `AB-D` | `100\|Saved` |
| 16 | LIST_SUBJECTS | | danh sách môn học |
| 20 | EXAM_QUESTION | | server gửi `100\|số câu\|số giây\|mã phòng` rồi các dòng câu hỏi |
| 21 | EXAM_RESULT | | server tự gửi `100\|đúng\|tổng\|mã phòng` khi hết giờ |
| 22 | ROOM_CANCELLED | | server tự gửi khi phòng bị hủy |
| 99 | ERROR | | mã lệnh không tồn tại |
| 100 | PING | | mã 101 (PONG), giữ kết nối |

Client đối chiếu mã phòng trong đề và kết quả để chỉ dừng đúng bài thi. Khi cập nhật từ
phiên bản gửi đề chưa có mã phòng, hãy biên dịch lại cả client và server bằng `make`.
Các mã trạng thái nằm trong `common/status.h`.

## Kiểm thử

```sh
make test                            # unit test và kiểm thử tích hợp
make coverage                        # đo độ phủ, báo lỗi nếu không vượt 90%
make loadtest CLIENTS=200 ROOMS=4    # load test
```

**Độ phủ dòng lệnh** (đo bằng `gcov` trên toàn bộ mã nguồn):

| Phạm vi | Độ phủ |
|---|---:|
| Unit test | **97,63%** (2.345/2.402 dòng) |
| Unit test và tích hợp | **98,08%** (2.356/2.402 dòng) |

Riêng `server/server_main.c` đạt 90,00% khi chạy unit test và 96,67% khi thêm kiểm thử tích hợp. Unit test chạy
`server_main()` trong tiến trình con và kết nối qua socket thật. Phần ngắt client im lặng được kiểm ở kiểm thử tích hợp.
Số dòng có thể lệch vài dòng giữa các lần chạy do thời điểm chạy của các luồng.

**Load test:** mỗi client đăng ký, đăng nhập, vào phòng, làm đề 50 câu. Một nửa nộp sớm, nửa còn lại để server
tự thu bài, sau đó mỗi client gửi dồn 50 yêu cầu. Kết quả đo trên WSL, ngày 20/12/2026:

| | 200 client, 4 phòng | 999 client, 10 phòng |
|---|---:|---:|
| Số lỗi | **0** | **0** |
| p95 đăng ký | 65,1 ms | 395,8 ms |
| p95 đăng nhập | 11,1 ms | 171,3 ms |
| p95 nhận đề | 41,3 ms | 19,1 ms |
| p95 nộp bài | 16,0 ms | 89,4 ms |
| p95 xem kết quả | 55,0 ms | 388,0 ms |
| Bài server tự thu khi hết giờ | 100 | 499 |

p95: 95% yêu cầu hoàn thành trong thời gian này. CSDL của load test đặt trong thư mục tạm của Linux.
Khi để dự án trên ổ Windows (`/mnt/c`) thì ghi đĩa chậm hơn.
