Lê Thị Thu Hằng, Đỗ Ngọc Tài

## Kiểm thử nhiều client cùng thi

Chạy `make clean && make all`, đảm bảo cổng `9000` đang trống, sau đó chạy:

```sh
python3 scripts/test_multi_client_exam.py
```

Script tự khởi chạy server và ba client trên localhost, dùng cơ sở dữ liệu tạm
tạo từ `database/schema.sql` và `database/seed.sql`, rồi đăng ký tài khoản,
tạo phòng, tham gia, nhận cùng đề và nộp bài. Dữ liệu kiểm thử được xóa khi
script kết thúc.
