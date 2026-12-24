CXX        := g++
CXXFLAGS   := -std=c++20 -O2 -Wall -Wextra -Wpedantic -Iinclude
ASAN_FLAGS := -std=c++20 -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Wpedantic -Iinclude
TEST_FLAGS := $(ASAN_FLAGS)

TARGET    := fata-g
SRC_DIR   := src
BUILD_DIR := build

SRC_FILES := $(wildcard $(SRC_DIR)/*.cpp $(SRC_DIR)/*/*.cpp)
MAIN_SRC  := $(SRC_DIR)/main.cpp
LIB_SRCS  := $(filter-out $(MAIN_SRC),$(SRC_FILES))
.PHONY: all asan test test-asan clean

all: $(TARGET)

$(TARGET): $(SRC_FILES)
	$(CXX) $(CXXFLAGS) $(SRC_FILES) -o $(TARGET)

asan:
	$(CXX) $(ASAN_FLAGS) $(LIB_SRCS) $(MAIN_SRC) -o $(TARGET)-asan

test: $(TARGET)
	$(CXX) $(CXXFLAGS) $(LIB_SRCS) tests/test_m1.cpp -o $(BUILD_DIR)/test_m1
	./$(BUILD_DIR)/test_m1
	$(CXX) $(CXXFLAGS) $(LIB_OBJS) tests/test_fault_sim_pfs.cpp -o $(BUILD_DIR)/test_fault_sim_pfs
	./$(BUILD_DIR)/test_fault_sim_pfs
	
test-asan: $(TARGET)
	$(CXX) $(ASAN_FLAGS) $(LIB_SRCS) tests/test_m1.cpp -o $(BUILD_DIR)/test_m1
	./$(BUILD_DIR)/test_m1

clean:
	rm -rf $(BUILD_DIR) $(TARGET) $(TARGET)-asan
