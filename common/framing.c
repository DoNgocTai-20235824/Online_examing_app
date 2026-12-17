#include "framing.h"
#include <errno.h>
#include <unistd.h>

ssize_t readn(int fd, void *buf, size_t n){
    char *p = buf;
    size_t left = n;
    while(left > 0){
        ssize_t got = read(fd, p, left);
        if(got < 0){
            if(errno == EINTR) continue;    // Bị tín hiệu ngắt: đọc lại
            return -1;
        }
        if(got == 0) break;
        p += got;
        left -= (size_t)got;
    }
    return (ssize_t)(n - left);
}

ssize_t writen(int fd, const void *buf, size_t n){
    const char *p = buf;
    size_t left = n;
    while(left > 0){
        ssize_t sent = write(fd, p, left);
        if(sent < 0){
            if(errno == EINTR) continue;
            return -1;
        }
        p += sent;
        left -= (size_t)sent;
    }
    return (ssize_t)n;
}
