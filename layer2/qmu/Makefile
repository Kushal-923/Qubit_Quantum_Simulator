# Qubit MU Quantum Emulator - Layer 2 in C++
#   make         build/qmu_compile  build/opti  build/mapping  build/routing  build/qmu_bench
#   make test    every test in one go: the C++ tests, then the command-line tests
#   make bench   gate counts and timing of every stage, on every test case and chip -> bench/
#   make asan    the tests again under AddressSanitizer + UndefinedBehaviorSanitizer
#   make clean
CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic
IR_DIR   ?= ../../ir
CPPFLAGS += -I. -Isrc -I$(IR_DIR)
B        ?= build

SRC := src/errors.cpp src/frontend.cpp src/topology.cpp src/target.cpp \
       src/opti.cpp src/mapping.cpp src/routing.cpp src/qmath.cpp src/translate.cpp \
       src/scheduler.cpp src/metrics.cpp src/backend.cpp src/check3.cpp src/compiler.cpp
HDR := $(IR_DIR)/quokka_ir.hpp src/layer2.hpp
OBJ := $(B)/obj/quokka_ir.o $(patsubst %.cpp,$(B)/obj/%.o,$(SRC))
LIB := $(B)/libqmu_layer2.a

all: $(B)/qmu_compile $(B)/opti $(B)/mapping $(B)/routing $(B)/qmu_bench

$(B)/obj/quokka_ir.o: $(IR_DIR)/quokka_ir.cpp $(HDR)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

$(B)/obj/%.o: %.cpp $(HDR)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

$(LIB): $(OBJ)
	@rm -f $@
	ar rcs $@ $^

$(B)/qmu_compile: tools/qmu_compile.cpp $(LIB)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(LIB) -o $@

$(B)/qmu_bench: tools/qmu_bench.cpp $(LIB)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(LIB) -o $@

$(B)/opti: tools/passes_main.cpp $(LIB)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DQMU_TOOL_OPTI $< $(LIB) -o $@

$(B)/mapping: tools/passes_main.cpp $(LIB)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DQMU_TOOL_MAPPING $< $(LIB) -o $@

$(B)/routing: tools/passes_main.cpp $(LIB)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DQMU_TOOL_ROUTING $< $(LIB) -o $@

$(B)/test_layer2: tests/test_layer2.cpp $(LIB)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(LIB) -o $@

test: all $(B)/test_layer2
	./$(B)/test_layer2
	B=$(B) bash tests/test_cli.sh

bench: $(B)/qmu_bench
	./$(B)/qmu_bench --out bench

asan:
	$(MAKE) B=build-asan CXXFLAGS="-std=c++17 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined" test

clean:
	rm -rf build build-asan

.PHONY: all test bench asan clean
