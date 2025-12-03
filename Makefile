CC = gcc
# -Wall -Wextra -Werror keeps the tree warning-clean (enforced in CI too)
CFLAGS ?= -Wall -Wextra -Werror -std=c99 -I./include -pthread -g
# The provided test fixtures are not held to -Werror (they predate this work
# and have unused-parameter style warnings); product code still is.
TEST_CFLAGS = $(filter-out -Werror,$(CFLAGS)) -Wno-format-truncation
LDFLAGS = -pthread

# Directories
SRC_DIR = src
BUILD_DIR = build
BIN_DIR = .

# Common source files
COMMON_SRCS = $(SRC_DIR)/common/logging.c $(SRC_DIR)/common/utils.c $(SRC_DIR)/common/network.c

# Object files
CLIENT_OBJS = $(BUILD_DIR)/client_main.o $(BUILD_DIR)/client.o $(BUILD_DIR)/logging.o $(BUILD_DIR)/utils.o $(BUILD_DIR)/network.o
NAMESERVER_OBJS = $(BUILD_DIR)/nameserver_main.o $(BUILD_DIR)/nameserver.o $(BUILD_DIR)/logging.o $(BUILD_DIR)/utils.o $(BUILD_DIR)/network.o
STORAGESERVER_OBJS = $(BUILD_DIR)/storageserver_main.o $(BUILD_DIR)/storageserver.o $(BUILD_DIR)/logging.o $(BUILD_DIR)/utils.o $(BUILD_DIR)/network.o

# Test object files
TEST_NETWORK_OBJS = $(BUILD_DIR)/test_network.o $(BUILD_DIR)/logging.o $(BUILD_DIR)/network.o
TEST_SS_OBJS = $(BUILD_DIR)/test_storageserver.o $(BUILD_DIR)/storageserver.o $(BUILD_DIR)/logging.o $(BUILD_DIR)/utils.o $(BUILD_DIR)/network.o
TEST_NS_OBJS = $(BUILD_DIR)/test_nameserver.o $(BUILD_DIR)/logging.o $(BUILD_DIR)/network.o
TEST_PHASE5_OBJS = $(BUILD_DIR)/test_phase5.o $(BUILD_DIR)/storageserver.o $(BUILD_DIR)/logging.o $(BUILD_DIR)/utils.o $(BUILD_DIR)/network.o
TEST_PHASE6_OBJS = $(BUILD_DIR)/test_phase6.o $(BUILD_DIR)/nameserver.o $(BUILD_DIR)/storageserver.o $(BUILD_DIR)/logging.o $(BUILD_DIR)/utils.o $(BUILD_DIR)/network.o
BENCH_OBJS = $(BUILD_DIR)/bench_hashmap.o $(BUILD_DIR)/utils.o

# Executable names
CLIENT_BIN = $(BIN_DIR)/client
NAMESERVER_BIN = $(BIN_DIR)/nameserver
STORAGESERVER_BIN = $(BIN_DIR)/storageserver
TEST_NETWORK_BIN = $(BIN_DIR)/test_network
TEST_SS_BIN = $(BIN_DIR)/test_storageserver
TEST_NS_BIN = $(BIN_DIR)/test_nameserver
TEST_PHASE5_BIN = $(BIN_DIR)/test_phase5
TEST_PHASE6_BIN = $(BIN_DIR)/test_phase6
BENCH_BIN = $(BIN_DIR)/bench_hashmap

# Targets
.PHONY: all clean logs test test-network test-ss test-ns test-phase5 test-phase6 \
        run-tests bench asan tsan help

all: $(CLIENT_BIN) $(NAMESERVER_BIN) $(STORAGESERVER_BIN)

test: test-network test-ss test-ns test-phase5 test-phase6

test-network: $(TEST_NETWORK_BIN)
test-ss: $(TEST_SS_BIN)
test-ns: $(TEST_NS_BIN)
test-phase5: $(TEST_PHASE5_BIN)
test-phase6: $(TEST_PHASE6_BIN)
bench: $(BENCH_BIN)

# Build and RUN the self-contained test binaries (the phase5/6 and storage
# server tests drive real logic in-process; test_nameserver needs a running
# server and is skipped here).
run-tests: $(TEST_NETWORK_BIN) $(TEST_SS_BIN) $(TEST_PHASE5_BIN) $(TEST_PHASE6_BIN)
	@echo "=== test_network ===";       ./$(TEST_NETWORK_BIN)
	@echo "=== test_storageserver ===";  ./$(TEST_SS_BIN)
	@echo "=== test_phase5 ===";         ./$(TEST_PHASE5_BIN)
	@echo "=== test_phase6 ===";         ./$(TEST_PHASE6_BIN)
	@echo "All in-process tests ran."

# AddressSanitizer + UndefinedBehaviorSanitizer build (catches the heap
# overflow / use-after-free class of bugs). Usage: make asan
asan:
	$(MAKE) clean
	$(MAKE) all CFLAGS="-Wall -Wextra -std=c99 -I./include -pthread -g -fsanitize=address,undefined -fno-omit-frame-pointer" \
	           LDFLAGS="-pthread -fsanitize=address,undefined"

# ThreadSanitizer build (catches the data races on shared NM/SS state).
# Usage: make tsan
tsan:
	$(MAKE) clean
	$(MAKE) all CFLAGS="-Wall -Wextra -std=c99 -I./include -pthread -g -fsanitize=thread -fno-omit-frame-pointer" \
	           LDFLAGS="-pthread -fsanitize=thread"

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

logs:
	@mkdir -p logs

# Executables
$(CLIENT_BIN): $(CLIENT_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

$(NAMESERVER_BIN): $(NAMESERVER_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

$(STORAGESERVER_BIN): $(STORAGESERVER_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

$(TEST_NETWORK_BIN): $(TEST_NETWORK_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

$(TEST_SS_BIN): $(TEST_SS_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

$(TEST_NS_BIN): $(TEST_NS_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

$(TEST_PHASE5_BIN): $(TEST_PHASE5_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

$(TEST_PHASE6_BIN): $(TEST_PHASE6_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

$(BENCH_BIN): $(BENCH_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

# Compilation rules
$(BUILD_DIR)/client_main.o: $(SRC_DIR)/client/main.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/client.o: $(SRC_DIR)/client/client.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/nameserver_main.o: $(SRC_DIR)/nameserver/nameserver_main.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/nameserver.o: $(SRC_DIR)/nameserver/nameserver.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/storageserver_main.o: $(SRC_DIR)/storageserver/storageserver_main.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

# storageserver.c builds many fixed-size paths as "<data_dir>/<name><suffix>".
# Filenames are validated to <=255 chars (is_valid_name_component) so these
# 1024-byte buffers cannot actually overflow, but gcc's -Wformat-truncation
# (a -Wextra heuristic, not a correctness check) can't prove it. We disable
# just that one heuristic here rather than inflate every path buffer.
$(BUILD_DIR)/storageserver.o: $(SRC_DIR)/storageserver/storageserver.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -Wno-format-truncation -c -o $@ $<

$(BUILD_DIR)/logging.o: $(SRC_DIR)/common/logging.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/utils.o: $(SRC_DIR)/common/utils.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/network.o: $(SRC_DIR)/common/network.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/test_network.o: tests/test_network.c | $(BUILD_DIR)
	$(CC) $(TEST_CFLAGS) -c -o $@ $<

$(BUILD_DIR)/test_storageserver.o: tests/test_storageserver.c | $(BUILD_DIR)
	$(CC) $(TEST_CFLAGS) -c -o $@ $<

$(BUILD_DIR)/test_nameserver.o: tests/test_nameserver.c | $(BUILD_DIR)
	$(CC) $(TEST_CFLAGS) -c -o $@ $<

$(BUILD_DIR)/test_phase5.o: tests/test_phase5.c | $(BUILD_DIR)
	$(CC) $(TEST_CFLAGS) -c -o $@ $<

$(BUILD_DIR)/test_phase6.o: tests/test_phase6.c | $(BUILD_DIR)
	$(CC) $(TEST_CFLAGS) -c -o $@ $<

$(BUILD_DIR)/bench_hashmap.o: tests/bench_hashmap.c | $(BUILD_DIR)
	$(CC) $(TEST_CFLAGS) -c -o $@ $<

clean:
	@rm -rf $(BUILD_DIR)
	@rm -f $(CLIENT_BIN) $(NAMESERVER_BIN) $(STORAGESERVER_BIN) \
	       $(TEST_NETWORK_BIN) $(TEST_SS_BIN) $(TEST_NS_BIN) \
	       $(TEST_PHASE5_BIN) $(TEST_PHASE6_BIN) $(BENCH_BIN)
	@echo "Cleaned build artifacts"

help:
	@echo "Available targets:"
	@echo "  make all          - Build client, nameserver, storageserver (default)"
	@echo "  make test         - Build all test binaries"
	@echo "  make run-tests    - Build and run the in-process test binaries"
	@echo "  make bench        - Build the hash map benchmark"
	@echo "  make asan         - Rebuild everything under ASan + UBSan"
	@echo "  make tsan         - Rebuild everything under ThreadSanitizer"
	@echo "  make clean        - Remove build artifacts"
	@echo "  make help         - Show this message"
