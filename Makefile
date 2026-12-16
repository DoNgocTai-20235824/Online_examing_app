CC = gcc
CFLAGS = -Wall -Wextra -Icommon -pthread
LDLIBS_SERVER = -lsqlite3

DB_OBJS = server/db/db.o server/db/hash.o server/db/db_query.o
ROOM_CONCURRENCY_TEST = tests/test_room_concurrency
ROOM_JOIN_TEST = tests/test_room_join
ROOM_START_TEST = tests/test_room_start
ROOM_RESULTS_TEST = tests/test_room_results
ROOM_SUBMIT_TEST = tests/test_room_submit
MULTI_CLIENT_EXAM_TEST = scripts/test_multi_client_exam

# Các mục tiêu
all: server_app client_app

# Biên dịch Server
server_app: server/server_main.o server/session.o server/logger.o server/practice.o server/grade.o server/account.o server/room.o server/result.o common/framing.o common/protocol.o common/message.o $(DB_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS_SERVER)

$(ROOM_CONCURRENCY_TEST): tests/test_room_concurrency.c server/room.c server/room.h server/logger.c server/logger.h server/grade.c server/grade.h server/session.h server/db/db_query.h database/schema.sql $(DB_OBJS)
	$(CC) $(CFLAGS) -Iserver -Iserver/db -o $@ tests/test_room_concurrency.c server/room.c server/grade.c server/logger.c $(DB_OBJS) $(LDLIBS_SERVER)

test-room-concurrency: $(ROOM_CONCURRENCY_TEST)
	./$(ROOM_CONCURRENCY_TEST)

$(ROOM_JOIN_TEST): tests/test_room_join.c server/room.c server/room.h server/logger.c server/logger.h server/grade.c server/grade.h server/session.h server/db/db_query.h database/schema.sql $(DB_OBJS)
	$(CC) $(CFLAGS) -Iserver -Iserver/db -o $@ tests/test_room_join.c server/room.c server/grade.c server/logger.c $(DB_OBJS) $(LDLIBS_SERVER)

test-room-join: $(ROOM_JOIN_TEST)
	./$(ROOM_JOIN_TEST)

$(ROOM_START_TEST): tests/test_room_start.c server/room.c server/room.h server/logger.c server/logger.h server/grade.c server/grade.h server/session.h server/db/db_query.h common/status.h database/schema.sql database/seed.sql $(DB_OBJS)
	$(CC) $(CFLAGS) -Iserver -Iserver/db -o $@ tests/test_room_start.c server/room.c server/grade.c server/logger.c $(DB_OBJS) $(LDLIBS_SERVER)

test-room-start: $(ROOM_START_TEST)
	./$(ROOM_START_TEST)

$(ROOM_RESULTS_TEST): tests/test_room_results.c server/room.c server/room.h server/logger.c server/logger.h server/grade.c server/grade.h server/result.c server/result.h server/session.h server/db/db_query.h common/status.h database/schema.sql $(DB_OBJS)
	$(CC) $(CFLAGS) -Iserver -Iserver/db -o $@ tests/test_room_results.c server/room.c server/grade.c server/logger.c server/result.c $(DB_OBJS) $(LDLIBS_SERVER)

test-room-results: $(ROOM_RESULTS_TEST)
	./$(ROOM_RESULTS_TEST)

$(ROOM_SUBMIT_TEST): tests/test_room_submit.c server/room.c server/room.h server/logger.c server/logger.h server/grade.c server/grade.h server/session.h server/db/db_query.h common/status.h database/schema.sql $(DB_OBJS)
	$(CC) $(CFLAGS) -Iserver -Iserver/db -o $@ tests/test_room_submit.c server/room.c server/grade.c server/logger.c $(DB_OBJS) $(LDLIBS_SERVER)

test-room-submit: $(ROOM_SUBMIT_TEST)
	./$(ROOM_SUBMIT_TEST)

$(MULTI_CLIENT_EXAM_TEST): scripts/test_multi_client_exam.c common/message.o common/protocol.o common/framing.o FORCE
	$(CC) $(CFLAGS) -o $@ scripts/test_multi_client_exam.c common/message.o common/protocol.o common/framing.o

test-multi-client-exam: server_app $(MULTI_CLIENT_EXAM_TEST)
	./$(MULTI_CLIENT_EXAM_TEST)

test-server-side:
	sh -n scripts/demo_server.sh
	$(MAKE) -B all test-room-concurrency test-room-join test-room-start test-room-results test-room-submit $(MULTI_CLIENT_EXAM_TEST)
	./$(MULTI_CLIENT_EXAM_TEST)
	./$(MULTI_CLIENT_EXAM_TEST)

demo-server:
	./scripts/demo_server.sh

# Biên dịch Client
client_app: client/client_main.o client/client_net.o client/ui.o client/exam_ui.o client/term.o common/framing.o common/protocol.o common/message.o
	$(CC) $(CFLAGS) -o $@ $^

# Phụ thuộc header của giao thức và message
client/client_main.o server/server_main.o common/protocol.o: common/protocol.h
server/server_main.o: server/room.h server/session.h server/account.h common/status.h
server/room.o: server/room.h server/session.h server/db/db_query.h common/status.h server/grade.h server/logger.h
server/server_main.o: server/room.h server/session.h server/account.h
server/logger.o: server/logger.h common/protocol.h
server/practice.o: server/practice.h server/grade.h server/session.h server/db/db_query.h common/status.h
server/grade.o: server/grade.h
server/result.o: server/result.h server/room.h server/db/db_query.h common/status.h
server/server_main.o: server/result.h
client/ui.o: client/ui.h client/exam_ui.h client/term.h
client/exam_ui.o: client/exam_ui.h common/protocol.h client/term.h
client/term.o: client/term.h
client/client_main.o: client/term.h
server/server_main.o: server/logger.h server/practice.h server/session.h
server/session.o: server/session.h common/status.h
common/message.o: common/message.c common/message.h common/protocol.h common/framing.h

# Biên dịch file object
%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f server/*.o server/db/*.o client/*.o common/*.o server_app client_app $(ROOM_CONCURRENCY_TEST) $(ROOM_JOIN_TEST) $(ROOM_START_TEST) $(ROOM_RESULTS_TEST) $(ROOM_SUBMIT_TEST) $(MULTI_CLIENT_EXAM_TEST)

FORCE:

.PHONY: all clean test-room-concurrency test-room-join test-room-start test-room-results test-room-submit test-multi-client-exam test-server-side demo-server FORCE
