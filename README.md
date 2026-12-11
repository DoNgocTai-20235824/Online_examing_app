Lê Thị Thu Hằng, Đỗ Ngọc Tài

## Kiểm thử stress nhiều client cùng thi

Chạy `make clean && make all`, sau đó:

```sh
make test-multi-client-exam
```

Test khởi chạy server cô lập trên một cổng tạm, tạo 20 client đồng thời cùng
đăng ký, tham gia một phòng, nhận cùng đề, nộp bài và đăng xuất. Một client
phụ ngắt kết nối giữa kỳ thi; test xác nhận server vẫn sống và kiểm tra log có
đủ 20 request nộp bài cùng 20 request đăng xuất. Cơ sở dữ liệu và log test
được tạo trong thư mục tạm.

Lưu ý: handler `OP_SUBMIT_EXAM` hiện trả điểm giả `SCORE: 8/10`; test này kiểm
tra đường truyền và phản hồi hiện có, không kiểm tra chấm điểm hay lưu bảng
điểm thật.
