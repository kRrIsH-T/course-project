CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -I./include -pthread -g
LDFLAGS = -pthread

# Directories
SRC_DIR = src
BUILD_DIR = build
BIN_DIR = .

# Common source files
COMMON_SRCS = $(SRC_DIR)/common/logging.c $(SRC_DIR)/common/utils.c $(SRC_DIR)/common/network.c

# Source files
CLIENT_SRCS = $(SRC_DIR)/client/main.c $(SRC_DIR)/client/client.c $(COMMON_SRCS)
NAMESERVER_SRCS = $(SRC_DIR)/nameserver/nameserver_main.c $(SRC_DIR)/nameserver/nameserver.c $(COMMON_SRCS)
STORAGESERVER_SRCS = $(SRC_DIR)/storageserver/storageserver_main.c $(SRC_DIR)/storageserver/storageserver.c $(COMMON_SRCS)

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

# Executable names
CLIENT_BIN = $(BIN_DIR)/client
NAMESERVER_BIN = $(BIN_DIR)/nameserver
STORAGESERVER_BIN = $(BIN_DIR)/storageserver
TEST_NETWORK_BIN = $(BIN_DIR)/test_network
TEST_SS_BIN = $(BIN_DIR)/test_storageserver
TEST_NS_BIN = $(BIN_DIR)/test_nameserver
TEST_PHASE5_BIN = $(BIN_DIR)/test_phase5
TEST_PHASE6_BIN = $(BIN_DIR)/test_phase6
# Targets
.PHONY: all clean logs test test-network test-ss test-ns test-phase5 test-phase6

all: $(CLIENT_BIN) $(NAMESERVER_BIN) $(STORAGESERVER_BIN)

test: test-network test-ss test-ns

test-network: $(TEST_NETWORK_BIN)

test-ss: $(TEST_SS_BIN)

test-ns: $(TEST_NS_BIN)

test-phase5: $(TEST_PHASE5_BIN)

test-phase6: $(TEST_PHASE6_BIN)
test-phase5: $(TEST_PHASE5_BIN)

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

logs:
	@mkdir -p logs

# Client executable
$(CLIENT_BIN): $(CLIENT_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

# Name Server executable
$(NAMESERVER_BIN): $(NAMESERVER_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

# Storage Server executable
$(STORAGESERVER_BIN): $(STORAGESERVER_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

# Test network executable
$(TEST_NETWORK_BIN): $(TEST_NETWORK_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

# Test storage server executable
$(TEST_SS_BIN): $(TEST_SS_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

# Test nameserver executable
$(TEST_NS_BIN): $(TEST_NS_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
# Test phase 5 executable
$(TEST_PHASE5_BIN): $(TEST_PHASE5_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

# Test phase 6 executable
$(TEST_PHASE6_BIN): $(TEST_PHASE6_OBJS) | logs
	$(CC) $(LDFLAGS) -o $@ $^
	@echo "Built: $@"

# Compilation rules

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

$(BUILD_DIR)/storageserver.o: $(SRC_DIR)/storageserver/storageserver.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/logging.o: $(SRC_DIR)/common/logging.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/utils.o: $(SRC_DIR)/common/utils.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/network.o: $(SRC_DIR)/common/network.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/test_network.o: tests/test_network.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/test_storageserver.o: tests/test_storageserver.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/test_nameserver.o: tests/test_nameserver.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/test_phase5.o: tests/test_phase5.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/test_phase6.o: tests/test_phase6.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	@rm -rf $(BUILD_DIR)
	@rm -f $(CLIENT_BIN) $(NAMESERVER_BIN) $(STORAGESERVER_BIN) $(TEST_NETWORK_BIN) $(TEST_SS_BIN) $(TEST_NS_BIN) $(TEST_PHASE5_BIN) $(TEST_PHASE6_BIN)
	@echo "Cleaned build artifacts"

help:
	@echo "Available targets:"
	@echo "  make all          - Build all executables (default)"
	@echo "  make test         - Build all tests"
	@echo "  make test-network - Build network test"
	@echo "  make test-ss      - Build storage server test"
	@echo "  make test-ns      - Build nameserver test"
	@echo "  make test-phase5  - Build phase 5 integration test"
	@echo "  make test-phase6  - Build phase 6 integration test"
	@echo "  make client       - Build client only"
	@echo "  make nameserver   - Build nameserver only"
	@echo "  make storageserver - Build storageserver only"
	@echo "  make clean        - Remove build artifacts"
	@echo "  make help         - Show this message"
	@echo "  make test-network - Build network test"
	@echo "  make test-ss      - Build storage server test"
	@echo "  make test-ns      - Build nameserver test"
	@echo "  make client       - Build client only"
	@echo "  make nameserver   - Build nameserver only"
	@echo "  make storageserver - Build storageserver only"
	@echo "  make clean        - Remove build artifacts"
	@echo "  make help         - Show this message"
