Lê Thị Thu Hằng, Đỗ Ngọc Tài

## Kiểm thử stress nhiều client cùng thi

Chạy `make clean && make all`, sau đó:

```sh
make test-multi-client-exam
```

Test khởi chạy server cô lập trên một cổng tạm, tạo 20 client đồng thời cùng
đăng ký, tham gia một phòng, nhận cùng đề, nộp bài và đăng xuất. Một client
phụ ngắt kết nối giữa kỳ thi; sau khi hết giờ, test xác nhận server vẫn sống,
cả 20 client trực tuyến nộp bài thành công và bảng điểm có đủ 21 thành viên
(client đã ngắt kết nối nhận 0 điểm). Test cũng kiểm tra log có đủ 20 request nộp bài
cùng 20 request đăng xuất. Cuối test, server nhận SIGINT khi còn một client
đang kết nối; test xác nhận socket được đóng, server thoát thành công và log
đã ghi sự kiện shutdown. Cơ sở dữ liệu và log test được tạo trong thư mục tạm.

Server xử lý Ctrl+C bằng cách ngừng nhận kết nối, dừng timer, đóng socket của
các client đang hoạt động, chờ các thread kết thúc rồi đóng SQLite và flush
file log. Server mặc định đóng kết nối không nhận dữ liệu trong 90 giây; client
CLI gửi PING định kỳ để giữ phiên trong lúc người dùng chờ hoặc làm bài. Có thể
đổi timeout (giây) bằng đối số thứ hai: `./server_app [port [timeout_seconds]]`.
Stress test kiểm tra client im lặng bị ngắt, client ping đều vẫn sống, đồng thời
chạy lại kịch bản 20 client.

Để chạy lại toàn bộ test server và lặp stress test hai lần:

```sh
make test-server-side
```

Để chạy demo tương tác theo mục 8 của `scripts/Task.docx`, mở terminal server:

```sh
make demo-server
```

Mở ba terminal client và chạy lệnh `client_app` được script in ra; mở terminal
thứ năm với lệnh `tail -f` được in ra để theo dõi log. Có thể chỉ định cổng và
idle timeout, ví dụ `./scripts/demo_server.sh 9000 90`. Dừng server bằng Ctrl+C.

Mỗi client nộp bài dạng `room_id|A,B,C`; test kiểm tra server trả đúng định
dạng `100|so_cau_dung|3`. Server chấm bằng `grade()` và lưu kết quả vào DB;
nộp lần hai, nộp khi phòng không RUNNING hoặc quá `end_time + 2` giây bị từ chối
với mã 208.
