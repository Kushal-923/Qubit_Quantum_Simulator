# Quantum Quokka - Layer 1.   Build: make     Test: make test     Clean: make clean
CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic
INC      := -Iinclude
SAMPLES  ?= samples
BUILD    := build
LIB_SRC  := src/circuit.cpp src/circuit_json.cpp src/decompose.cpp
HEADERS  := include/circuit.h include/decompose.h

all: $(BUILD)/layer1

$(BUILD)/layer1: $(LIB_SRC) src/main.cpp $(HEADERS)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INC) $(LIB_SRC) src/main.cpp -o $@

$(BUILD)/test_%: tests/test_%.cpp $(LIB_SRC) tests/mini_test.h $(HEADERS)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INC) -Itests $(LIB_SRC) $< -o $@

# ONE command runs every test; non-zero exit if anything fails.
test: $(BUILD)/test_validation $(BUILD)/test_roundtrip $(BUILD)/test_decompose
	./$(BUILD)/test_validation $(SAMPLES)
	./$(BUILD)/test_roundtrip $(SAMPLES)
	./$(BUILD)/test_decompose $(SAMPLES)
	@echo "ALL LAYER 1 TESTS PASSED"

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
