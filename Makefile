CXX        := g++
CXXFLAGS   := -std=c++20 -O2 -Wall -Wextra -Wpedantic -Iinclude
ASAN_FLAGS := -std=c++20 -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Wpedantic -Iinclude
TEST_FLAGS := $(ASAN_FLAGS)

TARGET    := fata-g
SRC_DIR   := src
BUILD_DIR := build

LIB_SRCS := \
	$(SRC_DIR)/cli.cpp \
	$(SRC_DIR)/circuit.cpp \
	$(SRC_DIR)/parser.cpp

MAIN_SRC := $(SRC_DIR)/main.cpp
LIB_OBJS := $(patsubst $(SRC_DIR)/%.cpp,$(BUILD_DIR)/%.o,$(LIB_SRCS))
MAIN_OBJ := $(BUILD_DIR)/main.o

.PHONY: all asan test test-asan clean

all: $(TARGET)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.cpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(TARGET): $(LIB_OBJS) $(MAIN_OBJ)
	$(CXX) $(CXXFLAGS) $^ -o $@

asan:
	$(CXX) $(ASAN_FLAGS) $(LIB_SRCS) $(MAIN_SRC) -o $(TARGET)-asan

test: $(TARGET)
	$(CXX) $(CXXFLAGS) $(LIB_SRCS) tests/test_m1.cpp -o $(BUILD_DIR)/test_m1
	./$(BUILD_DIR)/test_m1

test-asan: $(TARGET)
	$(CXX) $(ASAN_FLAGS) $(LIB_SRCS) tests/test_m1.cpp -o $(BUILD_DIR)/test_m1
	./$(BUILD_DIR)/test_m1

clean:
	rm -rf $(BUILD_DIR) $(TARGET) $(TARGET)-asan
