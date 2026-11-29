-- =============================================================
-- seed.sql
-- Ngân hàng 60 câu hỏi trắc nghiệm về Lập trình mạng.
--   - Độ khó: 20 easy, 27 medium, 13 hard
--   - Chủ đề (topic): network, tcp, udp, socket, io, thread, application
--   - Đáp án đúng phân bố đều: 15 A, 15 B, 15 C, 15 D
-- Chạy sau schema.sql. Dùng INSERT OR IGNORE với id cố định nên
-- có thể chạy lại nhiều lần mà không sinh bản ghi trùng.
-- =============================================================

INSERT OR IGNORE INTO questions (id, content, option_a, option_b, option_c, option_d, answer, difficulty, topic) VALUES
-- ---------------------------- EASY ----------------------------
(1,  'TCP hoạt động ở tầng nào của mô hình OSI?', 'Tầng 2', 'Tầng 3', 'Tầng 4', 'Tầng 7', 'C', 'easy', 'network'),
(2,  'Cổng mặc định của HTTP là?', '21', '80', '443', '8080', 'B', 'easy', 'network'),
(5,  'Giao thức nào không hướng kết nối?', 'TCP', 'UDP', 'FTP', 'SMTP', 'B', 'easy', 'network'),
(6,  'Cổng mặc định của HTTPS là?', '80', '22', '25', '443', 'D', 'easy', 'application'),
(7,  'Địa chỉ IPv4 có độ dài bao nhiêu bit?', '32', '64', '128', '16', 'A', 'easy', 'network'),
(8,  'Địa chỉ IPv6 có độ dài bao nhiêu bit?', '32', '128', '64', '256', 'B', 'easy', 'network'),
(9,  'Địa chỉ 127.0.0.1 là loại địa chỉ gì?', 'Broadcast', 'Gateway mặc định', 'Loopback', 'Multicast', 'C', 'easy', 'network'),
(10, 'Giao thức nào dùng để phân giải tên miền thành địa chỉ IP?', 'DHCP', 'ARP', 'ICMP', 'DNS', 'D', 'easy', 'application'),
(11, 'Giao thức nào ánh xạ địa chỉ IP sang địa chỉ MAC trong mạng LAN?', 'ARP', 'DNS', 'NAT', 'ICMP', 'A', 'easy', 'network'),
(12, 'Lệnh ping sử dụng giao thức nào?', 'TCP', 'UDP', 'ICMP', 'ARP', 'C', 'easy', 'network'),
(13, 'Cổng mặc định của SSH là?', '22', '21', '23', '25', 'A', 'easy', 'application'),
(14, 'Mô hình OSI có bao nhiêu tầng?', '4', '5', '6', '7', 'D', 'easy', 'network'),
(15, 'Địa chỉ MAC có độ dài bao nhiêu bit?', '48', '32', '64', '128', 'A', 'easy', 'network'),
(16, 'Hàm socket() trả về giá trị nào khi thất bại?', '0', '-1', 'NULL', '1', 'B', 'easy', 'socket'),
(17, 'Hằng số nào dùng để tạo socket TCP?', 'SOCK_DGRAM', 'SOCK_RAW', 'SOCK_STREAM', 'SOCK_SEQPACKET', 'C', 'easy', 'socket'),
(18, 'Hằng số nào dùng để tạo socket UDP?', 'SOCK_STREAM', 'SOCK_RAW', 'AF_INET', 'SOCK_DGRAM', 'D', 'easy', 'socket'),
(19, 'Họ địa chỉ AF_INET tương ứng với giao thức nào?', 'IPv4', 'IPv6', 'Unix domain socket', 'Bluetooth', 'A', 'easy', 'socket'),
(20, 'Hàm nào dùng để đóng socket trên Linux?', 'end()', 'close()', 'free()', 'exit()', 'B', 'easy', 'socket'),
(21, 'Giao thức nào đảm bảo dữ liệu đến đích đúng thứ tự?', 'UDP', 'IP', 'TCP', 'ICMP', 'C', 'easy', 'tcp'),
(22, 'Số hiệu cổng (port number) có độ dài bao nhiêu bit?', '8', '32', '48', '16', 'D', 'easy', 'network'),

-- --------------------------- MEDIUM ---------------------------
(3,  'Hàm nào dùng để chuyển số nguyên 32 bit sang thứ tự byte mạng?', 'htons', 'ntohl', 'htonl', 'inet_pton', 'C', 'medium', 'socket'),
(4,  'Hàm accept() trả về giá trị gì khi thành công?', 'Địa chỉ IP client', 'Socket descriptor mới', 'Số byte nhận', '0', 'B', 'medium', 'socket'),
(23, 'Bắt tay 3 bước (three-way handshake) của TCP gồm các gói tin theo thứ tự nào?', 'SYN, ACK, FIN', 'SYN, SYN-ACK, ACK', 'ACK, SYN, SYN-ACK', 'SYN, FIN, ACK', 'B', 'medium', 'tcp'),
(24, 'Trình tự gọi hàm đúng ở phía server TCP là?', 'socket, listen, bind, accept', 'socket, connect, listen, accept', 'socket, bind, listen, accept', 'bind, socket, accept, listen', 'C', 'medium', 'socket'),
(25, 'Client TCP gọi hàm nào để thiết lập kết nối tới server?', 'accept()', 'bind()', 'listen()', 'connect()', 'D', 'medium', 'socket'),
(26, 'Hàm htons() dùng để làm gì?', 'Chuyển số 16 bit từ thứ tự byte của máy sang thứ tự byte mạng', 'Chuyển số 32 bit từ thứ tự byte mạng sang thứ tự byte của máy', 'Chuyển chuỗi địa chỉ IP sang dạng nhị phân', 'Phân giải tên miền', 'A', 'medium', 'socket'),
(27, 'Thứ tự byte mạng (network byte order) là?', 'Little-endian', 'Big-endian', 'Tùy hệ điều hành', 'Tùy kiến trúc CPU', 'B', 'medium', 'socket'),
(28, 'Hàm inet_pton() dùng để làm gì?', 'Chuyển địa chỉ IP dạng nhị phân sang chuỗi', 'Phân giải tên miền thành địa chỉ IP', 'Chuyển địa chỉ IP dạng chuỗi sang dạng nhị phân', 'Lấy địa chỉ của đầu bên kia kết nối', 'C', 'medium', 'socket'),
(29, 'Tham số backlog trong hàm listen() có ý nghĩa gì?', 'Số byte tối đa của bộ đệm nhận', 'Số luồng tối đa của server', 'Thời gian chờ kết nối', 'Độ dài hàng đợi các kết nối đang chờ accept()', 'D', 'medium', 'socket'),
(30, 'recv() trả về 0 trên socket TCP có nghĩa là gì?', 'Phía bên kia đã đóng kết nối bình thường', 'Có lỗi xảy ra', 'Chưa có dữ liệu đến', 'Bộ đệm nhận bị đầy', 'A', 'medium', 'socket'),
(31, 'Hàm nào dùng để gửi một datagram UDP tới một địa chỉ cụ thể?', 'send()', 'sendto()', 'write()', 'connect()', 'B', 'medium', 'udp'),
(32, 'Hàm nào nhận dữ liệu UDP đồng thời lấy được địa chỉ người gửi?', 'recv()', 'read()', 'recvfrom()', 'accept()', 'C', 'medium', 'udp'),
(33, 'Tùy chọn SO_REUSEADDR thường được dùng để làm gì?', 'Tăng kích thước bộ đệm gửi', 'Cho phép gửi broadcast', 'Bật cơ chế keep-alive', 'Cho phép bind lại cổng khi socket cũ còn ở trạng thái TIME_WAIT', 'D', 'medium', 'socket'),
(34, 'Vì sao một lần gọi recv() trên TCP có thể không nhận đủ một thông điệp của ứng dụng?', 'TCP là luồng byte, không giữ ranh giới thông điệp', 'TCP làm mất gói tin', 'recv() chỉ đọc 1 byte mỗi lần', 'Server gửi quá chậm', 'A', 'medium', 'tcp'),
(35, 'Cách phổ biến để đóng khung (framing) thông điệp trên TCP là?', 'Gửi mỗi thông điệp bằng một socket riêng', 'Thêm header chứa độ dài payload trước phần dữ liệu', 'Gọi sleep() giữa các thông điệp', 'Chuyển sang gửi bằng UDP', 'B', 'medium', 'tcp'),
(36, 'Giao thức UDP có đặc điểm nào sau đây?', 'Đảm bảo thứ tự gói tin', 'Có cơ chế kiểm soát tắc nghẽn', 'Giữ ranh giới giữa các datagram', 'Có bắt tay 3 bước', 'C', 'medium', 'udp'),
(37, 'Trạng thái TIME_WAIT của TCP xuất hiện ở phía nào?', 'Phía nhận FIN trước', 'Luôn ở phía server', 'Luôn ở phía client', 'Phía chủ động đóng kết nối trước', 'D', 'medium', 'tcp'),
(38, 'Hàm getpeername() trả về thông tin gì?', 'Địa chỉ của đầu bên kia kết nối', 'Địa chỉ cục bộ của socket', 'Tên máy chủ', 'Danh sách giao diện mạng', 'A', 'medium', 'socket'),
(39, 'Hàm select() trong lập trình mạng dùng để làm gì?', 'Chọn giao thức cho socket', 'Theo dõi nhiều descriptor xem cái nào sẵn sàng đọc/ghi', 'Chọn một cổng ngẫu nhiên', 'Tạo luồng mới', 'B', 'medium', 'io'),
(40, 'Macro nào thêm một descriptor vào tập fd_set?', 'FD_ZERO', 'FD_ISSET', 'FD_SET', 'FD_CLR', 'C', 'medium', 'io'),
(41, 'Trong mô hình mỗi client một luồng, vì sao thường gọi pthread_detach()?', 'Để luồng chạy nhanh hơn', 'Để các luồng dùng chung stack', 'Để tránh deadlock', 'Để tài nguyên luồng tự giải phóng khi kết thúc mà không cần join', 'D', 'medium', 'thread'),
(42, 'Khi nhiều luồng cùng ghi vào một socket, cần làm gì để dữ liệu không bị trộn lẫn?', 'Dùng mutex bảo vệ thao tác gửi', 'Dùng nhiều cổng khác nhau', 'Tăng kích thước bộ đệm', 'Gọi fflush() sau mỗi lần gửi', 'A', 'medium', 'thread'),
(43, 'Mã trạng thái HTTP 404 có nghĩa là gì?', 'Lỗi máy chủ', 'Không tìm thấy tài nguyên', 'Thành công', 'Chuyển hướng', 'B', 'medium', 'application'),
(44, 'Giao thức nào dùng để chuyển thư điện tử giữa các máy chủ mail?', 'POP3', 'IMAP', 'SMTP', 'FTP', 'C', 'medium', 'application'),
(45, 'Truy vấn DNS thông thường sử dụng giao thức và cổng nào?', 'TCP cổng 80', 'TCP cổng 25', 'UDP cổng 67', 'UDP cổng 53', 'D', 'medium', 'application'),
(46, 'Ghi vào socket TCP mà đầu bên kia đã đóng có thể sinh ra tín hiệu nào?', 'SIGPIPE', 'SIGSEGV', 'SIGINT', 'SIGCHLD', 'A', 'medium', 'socket'),
(47, 'Hàm getaddrinfo() dùng để làm gì?', 'Phân giải tên máy/dịch vụ thành danh sách địa chỉ socket', 'Lấy địa chỉ MAC', 'Đọc bảng định tuyến', 'Lấy thời gian hệ thống', 'A', 'medium', 'socket'),

-- ---------------------------- HARD ----------------------------
(48, 'Thuật toán Nagle trong TCP có tác dụng gì và tùy chọn nào dùng để tắt nó?', 'Mã hóa dữ liệu; SO_SECURE', 'Tăng cửa sổ nhận; SO_RCVBUF', 'Gộp các gói nhỏ để giảm số segment; TCP_NODELAY', 'Giữ kết nối sống; SO_KEEPALIVE', 'C', 'hard', 'tcp'),
(49, 'Cửa sổ trượt (sliding window) của TCP chủ yếu phục vụ mục đích gì?', 'Mã hóa dữ liệu', 'Phân giải địa chỉ', 'Định tuyến gói tin', 'Điều khiển luồng (flow control)', 'D', 'hard', 'tcp'),
(50, 'Với socket non-blocking, gọi recv() khi chưa có dữ liệu sẽ xảy ra điều gì?', 'Trả về -1 và errno là EAGAIN/EWOULDBLOCK', 'Trả về 0', 'Chặn cho đến khi có dữ liệu', 'Socket bị đóng', 'A', 'hard', 'io'),
(51, 'Ưu điểm chính của epoll so với select() khi có rất nhiều kết nối là?', 'Hỗ trợ được UDP', 'Chi phí không tăng tuyến tính theo tổng số descriptor được theo dõi', 'Chạy được trên Windows', 'Không cần dùng file descriptor', 'B', 'hard', 'io'),
(52, 'send() trên socket TCP có thể trả về số byte nhỏ hơn yêu cầu. Cách xử lý đúng là?', 'Bỏ qua phần còn lại', 'Đóng kết nối', 'Lặp gọi send() cho phần còn lại đến khi gửi hết (writen)', 'Gọi recv() trước rồi gửi lại từ đầu', 'C', 'hard', 'socket'),
(53, 'shutdown(fd, SHUT_WR) khác close(fd) ở điểm nào?', 'Không khác gì', 'Hủy cả hai chiều ngay lập tức', 'Chỉ giải phóng bộ nhớ của socket', 'Chỉ đóng chiều gửi (gửi FIN) nhưng vẫn nhận được dữ liệu', 'D', 'hard', 'tcp'),
(54, 'Một kết nối TCP được xác định duy nhất bởi bộ thông tin nào?', 'IP nguồn, cổng nguồn, IP đích, cổng đích', 'Chỉ IP đích và cổng đích', 'Chỉ địa chỉ MAC hai đầu', 'Số thứ tự (sequence number) ban đầu', 'A', 'hard', 'tcp'),
(55, 'Hai luồng cùng kiểm tra "username đã đăng nhập chưa" rồi mới gán đăng nhập có thể gây race condition. Cách khắc phục đúng là?', 'Thêm sleep() giữa hai bước', 'Thực hiện kiểm tra và gán trong cùng một lần khóa mutex', 'Tăng số luồng của server', 'Lưu trạng thái vào biến toàn cục', 'B', 'hard', 'thread'),
(56, 'Trong giai đoạn slow start của TCP, cửa sổ tắc nghẽn (cwnd) thay đổi như thế nào?', 'Tăng tuyến tính 1 MSS mỗi RTT', 'Giữ nguyên', 'Tăng gần gấp đôi sau mỗi RTT', 'Giảm một nửa sau mỗi RTT', 'C', 'hard', 'tcp'),
(57, 'Vì sao phải kiểm tra điều kiện trong vòng lặp while khi dùng pthread_cond_wait()?', 'Để tăng hiệu năng', 'Vì hàm không cần mutex', 'Vì hàm luôn trả về lỗi', 'Vì có thể bị đánh thức giả (spurious wakeup) hoặc điều kiện đã thay đổi', 'D', 'hard', 'thread'),
(58, 'Gửi trực tiếp một struct C qua mạng giữa hai máy khác kiến trúc có rủi ro gì?', 'Khác thứ tự byte và khác padding/căn lề giữa các trình biên dịch', 'Không có rủi ro gì', 'Socket không cho phép gửi struct', 'Dữ liệu tự động bị mã hóa', 'A', 'hard', 'socket'),
(59, 'Thời gian một socket nằm ở trạng thái TIME_WAIT thường bằng bao nhiêu?', '1 RTT', '2 lần MSL (Maximum Segment Lifetime)', '10 lần RTO', 'Vô hạn cho đến khi khởi động lại máy', 'B', 'hard', 'tcp'),
(60, 'Server dùng một luồng cho mỗi client gặp hạn chế gì khi số client rất lớn?', 'Không hỗ trợ TCP', 'Không thể dùng mutex', 'Client không gửi được dữ liệu', 'Tốn bộ nhớ stack và chi phí chuyển ngữ cảnh lớn', 'D', 'hard', 'thread');
