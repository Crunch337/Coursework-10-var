CMAKE ?= cmake
BUILD_DIR ?= build

all:
	$(CMAKE) -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Release
	$(CMAKE) --build $(BUILD_DIR) --parallel

run: all
	./$(BUILD_DIR)/bin/store_sim

test: all
	ctest --test-dir $(BUILD_DIR) -C Release --output-on-failure

clean:
	$(CMAKE) -E rm -rf $(BUILD_DIR)

.PHONY: all run test clean
