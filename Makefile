CXX        := g++
CXXFLAGS   := -std=c++20 -O2 -Wall -Wextra -Wpedantic -Iinclude
ASAN_FLAGS := -std=c++20 -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Wpedantic -Iinclude
TEST_FLAGS := $(ASAN_FLAGS)

TARGET    := fata-g
SRC_DIR   := src
BUILD_DIR := build

# Matches src/*.cpp and src/*/*.cpp (including src/atpg/atpg.cpp), excluding duplicate circuit.cpp.
SRC_FILES := $(filter-out $(SRC_DIR)/faults/circuit.cpp,$(wildcard $(SRC_DIR)/*.cpp $(SRC_DIR)/*/*.cpp))
MAIN_SRC  := $(SRC_DIR)/main.cpp
LIB_SRCS  := $(filter-out $(MAIN_SRC),$(SRC_FILES))

.PHONY: all asan test test-asan test-atpg clean

all: $(TARGET)

$(TARGET): $(SRC_FILES)
	$(CXX) $(CXXFLAGS) $(SRC_FILES) -o $(TARGET)

asan:
	$(CXX) $(ASAN_FLAGS) $(SRC_FILES) -o $(TARGET)-asan

test: $(TARGET)
	mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(LIB_SRCS) tests/test_m1.cpp -o $(BUILD_DIR)/test_m1
	./$(BUILD_DIR)/test_m1
	$(CXX) $(CXXFLAGS) $(LIB_SRCS) tests/test_fault_sim_pfs.cpp -o $(BUILD_DIR)/test_fault_sim_pfs
	./$(BUILD_DIR)/test_fault_sim_pfs

test-asan:
	mkdir -p $(BUILD_DIR)
	$(CXX) $(ASAN_FLAGS) $(LIB_SRCS) tests/test_m1.cpp -o $(BUILD_DIR)/test_m1
	./$(BUILD_DIR)/test_m1

test-atpg:
	mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(LIB_SRCS) tests/test_m5.cpp -o $(BUILD_DIR)/test_m5
	./$(BUILD_DIR)/test_m5

clean:
	rm -rf $(BUILD_DIR) $(TARGET) $(TARGET)-asan
```[cite: 3, 7, 14]

<Steps>
  <Step subtitle="Verify wildcard match" title="Check which sources Make selects">
    ```bash
    make -n all
    ```
    *Verification:* The `g++` command lists `src/atpg/atpg.cpp` and does not list `src/faults/circuit.cpp`[cite: 3, 7, 14].
  </Step>
  <Step subtitle="Build and run ATPG test" title="Compile the project and run test_m5">
    ```bash
    make test-atpg
    ```
    *Verification:* `fata-g` and `build/test_m5` link without duplicate-symbol errors, and `test_m5` exits `0`.
  </Step>
</Steps>