# make           biên dịch server_app và client_app
# make test      chạy toàn bộ unit test
# make coverage  chạy unit test và đo độ phủ, báo lỗi nếu <= 90%
# make loadtest  kiểm thử chịu tải (vd: make loadtest CLIENTS=500 ROOMS=10)
# make clean     xóa mọi file sinh ra khi biên dịch

CC      = gcc
CFLAGS  = -Wall -Wextra -g -Icommon -Iserver -Iclient -pthread -MMD -MP
LDLIBS  = -lsqlite3 -lutil
BUILD   = build

COMMON  = common/protocol.c common/framing.c common/message.c common/text.c
SERVER  = $(wildcard server/*.c server/db/*.c)
CLIENT  = $(wildcard client/*.c)
TESTS   = test_common test_db test_session test_handlers test_room test_server test_client

CLIENTS = 200
ROOMS   = 4

objs = $(patsubst %.c,$(BUILD)/$(1)/%.o,$(2))

all: server_app client_app

server_app: $(call objs,app,$(SERVER) $(COMMON))
	$(CC) -pthread -o $@ $^ -lsqlite3

client_app: $(call objs,app,$(CLIENT) $(COMMON))
	$(CC) -pthread -o $@ $^

$(BUILD)/app/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -O2 -c $< -o $@

# Bản dùng cho test: có đo độ phủ, main() được đổi tên để test gọi được
$(BUILD)/cov/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -O0 --coverage -DPING_INTERVAL_MS=300 $(if $(filter %_main.c,$<),-Dmain=$(basename $(notdir $<))) -c $< -o $@

$(BUILD)/tests/%.o: tests/%.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -O1 -c $< -o $@

$(BUILD)/tests/load_test: $(BUILD)/tests/load_test.o $(call objs,app,$(COMMON))
	$(CC) -pthread -o $@ $^

$(BUILD)/tests/test_%: $(BUILD)/tests/test_%.o $(call objs,cov,$(SERVER) $(CLIENT) $(COMMON))
	$(CC) -pthread --coverage -o $@ $^ $(LDLIBS)

test: $(addprefix $(BUILD)/tests/,$(TESTS))
	@for t in $(TESTS); do ./$(BUILD)/tests/$$t || exit 1; done

coverage:
	@find $(BUILD) -name '*.gcda' -delete 2>/dev/null || true
	@$(MAKE) --no-print-directory test
	@sh tests/coverage.sh $(BUILD)/cov 90

loadtest: server_app $(BUILD)/tests/load_test
	./$(BUILD)/tests/load_test $(CLIENTS) $(ROOMS)

clean:
	rm -rf $(BUILD) server_app client_app

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

.PHONY: all test coverage loadtest clean
.SECONDARY:
