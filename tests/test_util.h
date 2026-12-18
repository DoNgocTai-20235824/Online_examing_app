#ifndef TEST_UTIL_H
#define TEST_UTIL_H

#include "db/db.h"
#include "message.h"
#include "session.h"
#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int g_checks __attribute__((unused));

#define CHECK(cond) do {                                                      \
    __atomic_add_fetch(&g_checks, 1, __ATOMIC_RELAXED);                      \
    if(!(cond)){                                                              \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
        exit(1);                                                              \
    }                                                                         \
} while(0)

#define CHECK_STR(actual, expected) do {                                      \
    const char *a_ = (actual);                                                \
    __atomic_add_fetch(&g_checks, 1, __ATOMIC_RELAXED);                      \
    if(strcmp(a_, expected) != 0){                                            \
        fprintf(stderr, "FAIL %s:%d: nhận \"%s\", mong đợi \"%s\"\n",         \
                __FILE__, __LINE__, a_, expected);                            \
        exit(1);                                                              \
    }                                                                         \
} while(0)

#define STARTS_WITH(s, prefix) (strncmp((s), (prefix), strlen(prefix)) == 0)
#define TEST_PASS() fprintf(stderr, "PASS %-22s %4d phép kiểm tra\n", __FILE__, g_checks)

__attribute__((unused)) static void silence_stdout(void){
    CHECK(freopen("/dev/null", "w", stdout) != NULL);
}

/* CSDL trong bộ nhớ, có sẵn bảng; with_seed: nạp thêm ngân hàng câu hỏi */
__attribute__((unused)) static void open_memory_db(int with_seed){
    CHECK(db_connect(":memory:") == 0);
    CHECK(db_exec_file(DB_SCHEMA_PATH) == 0);
    if(with_seed) CHECK(db_exec_file(DB_SEED_PATH) == 0);
}

typedef struct {
    ClientSession *session;     // Đầu server
    int fd;                     // Đầu client
} Peer;

__attribute__((unused)) static Peer peer_open(void){
    int fds[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
    Peer p = { session_alloc(fds[0]), fds[1] };
    CHECK(p.session != NULL);
    return p;
}

__attribute__((unused)) static void peer_close(Peer *p){
    int fd = p->session->sockfd;
    session_free(p->session);
    close(fd);
    close(p->fd);
}

/* Chờ tối đa 10 giây; opcode có thể NULL */
__attribute__((unused)) static const char *read_reply(int fd, uint16_t *opcode){
    static __thread char buf[MAX_PAYLOAD_SIZE + 1];
    struct timeval timeout = { .tv_sec = 10 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    Header hdr;
    CHECK(recv_msg(fd, &hdr, buf, sizeof(buf)) >= 0);
    if(opcode) *opcode = hdr.opcode;
    return buf;
}

int server_main(int argc, char *argv[]);
int client_main(int argc, char *argv[]);

__attribute__((unused)) static int free_port(void){
    struct sockaddr_in addr = { .sin_family = AF_INET };
    socklen_t len = sizeof(addr);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    CHECK(getsockname(fd, (struct sockaddr *)&addr, &len) == 0);
    close(fd);
    return ntohs(addr.sin_port);
}

/* Chỉ dùng hai tệp SQL, không sao chép dữ liệu của người dùng. */
__attribute__((unused)) static void enter_temp_dir(char dir[32]){
    char schema[PATH_MAX], seed[PATH_MAX];
    CHECK(realpath(DB_SCHEMA_PATH, schema) != NULL && realpath(DB_SEED_PATH, seed) != NULL);
    strcpy(dir, "/tmp/exam-test-XXXXXX");
    CHECK(mkdtemp(dir) != NULL);
    CHECK(chdir(dir) == 0);
    CHECK(mkdir("database", 0700) == 0);
    CHECK(symlink(schema, DB_SCHEMA_PATH) == 0 && symlink(seed, DB_SEED_PATH) == 0);
}

__attribute__((unused)) static void remove_temp_dir(const char *dir){
    char here[PATH_MAX];
    CHECK(getcwd(here, sizeof(here)) && strcmp(here, dir) == 0 && STARTS_WITH(dir, "/tmp/exam-test-"));
    CHECK(unlink(DB_SCHEMA_PATH) == 0 && unlink(DB_SEED_PATH) == 0);
    CHECK(unlink(DB_DEFAULT_PATH) == 0 || errno == ENOENT);
    CHECK(unlink("server.log") == 0 || errno == ENOENT);
    CHECK(rmdir("database") == 0);
    CHECK(chdir("/") == 0 && rmdir(dir) == 0);
}

__attribute__((unused)) static int connect_to(int port){
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    for(int i = 0; i < 100; i++){
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if(connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) return fd;
        close(fd);
        usleep(100000);
    }
    CHECK(!"khong ket noi duoc toi server");
    return -1;
}

__attribute__((unused)) static const char *request(int fd, uint16_t opcode, const char *payload){
    CHECK(send_msg(fd, opcode, payload, (uint32_t)strlen(payload)) > 0);
    return read_reply(fd, NULL);
}

__attribute__((unused)) static pid_t start_server(int port, const char *idle_timeout){
    pid_t pid = fork();
    CHECK(pid >= 0);
    if(pid == 0){
        char port_text[16];
        snprintf(port_text, sizeof(port_text), "%d", port);
        char *argv[] = {"server_app", port_text, (char *)idle_timeout, NULL};
        exit(server_main(3, argv));
    }
    close(connect_to(port));
    return pid;
}

__attribute__((unused)) static int wait_exit(pid_t pid){
    int status;
    while(waitpid(pid, &status, 0) != pid) CHECK(errno == EINTR);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

__attribute__((unused)) static int stop_server(pid_t pid){
    CHECK(pid > 0 && kill(pid, SIGINT) == 0);
    return wait_exit(pid);
}

__attribute__((unused)) static const char *read_file(const char *path){
    static char buf[1 << 20];
    FILE *f = fopen(path, "r");
    CHECK(f != NULL);
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

#endif
