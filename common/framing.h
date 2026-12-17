/* TCP là luồng byte: một lần read() / write() có thể không đủ n byte nên phải lặp */
#ifndef FRAMING_H
#define FRAMING_H

#include <sys/types.h>

/* @return Số byte đã đọc, < n nếu đối phương đóng kết nối; -1 nếu lỗi */
ssize_t readn(int fd, void *buf, size_t n);

ssize_t writen(int fd, const void *buf, size_t n);

#endif
