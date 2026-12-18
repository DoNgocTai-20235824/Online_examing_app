CC      = gcc
CFLAGS  = -Wall -Wextra -g -Icommon -Iserver -Iclient -pthread -MMD -MP
LDLIBS  = -lsqlite3 -lutil
BUILD   = build

COMMON  = common/protocol.c common/framing.c common/message.c common/text.c
SERVER  = $(wildcard server/*.c server/db/*.c)
CLIENT  = $(wildcard client/*.c)
UNIT_TESTS = test_common test_db test_session test_handlers test_room
SOURCES = $(SERVER) $(CLIENT) $(COMMON)

CLIENTS = 200
ROOMS   = 4

objs = $(patsubst %.c,$(BUILD)/$(1)/%.o,$(2))
COV_OBJS = $(call objs,cov,$(SOURCES))

all: server_app client_app

server_app: $(call objs,app,$(SERVER) $(COMMON))
	$(CC) -pthread -o $@ $^ -lsqlite3

client_app: $(call objs,app,$(CLIENT) $(COMMON))
	$(CC) -pthread -o $@ $^

$(BUILD)/app/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -O2 -c $< -o $@

# Đổi tên hai hàm main để liên kết client và server vào cùng chương trình kiểm thử.
$(BUILD)/cov/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -O0 --coverage -DPING_INTERVAL_MS=300 $(if $(filter %_main.c,$<),-Dmain=$(basename $(notdir $<))) -c $< -o $@

$(BUILD)/tests/%.o: tests/%.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -O1 -c $< -o $@

$(BUILD)/tests/load_test: $(BUILD)/tests/load_test.o $(call objs,app,$(COMMON))
	$(CC) -pthread -o $@ $^

$(BUILD)/tests/test_%: $(BUILD)/tests/test_%.o $(COV_OBJS)
	$(CC) -pthread --coverage -o $@ $^ $(LDLIBS)

unit: $(addprefix $(BUILD)/tests/,$(UNIT_TESTS) test_client test_server)
	@for t in $(UNIT_TESTS); do ./$(BUILD)/tests/$$t || exit 1; done
	@./$(BUILD)/tests/test_server --unit
	@./$(BUILD)/tests/test_client --unit

integration: $(BUILD)/tests/test_server $(BUILD)/tests/test_client
	@./$(BUILD)/tests/test_server --integration
	@./$(BUILD)/tests/test_client --integration

test: unit integration

coverage:
	@rm -f $(COV_OBJS:.o=.gcda)
	@$(MAKE) --no-print-directory unit
	@echo "Coverage - unit tests"
	@sh tests/coverage.sh $(BUILD)/cov 90
	@$(MAKE) --no-print-directory integration
	@echo "Coverage - unit + integration"
	@sh tests/coverage.sh $(BUILD)/cov 90

loadtest: server_app $(BUILD)/tests/load_test
	./$(BUILD)/tests/load_test $(CLIENTS) $(ROOMS)

clean:
	rm -rf $(BUILD) server_app client_app

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

.PHONY: all unit integration test coverage loadtest clean
.SECONDARY:
