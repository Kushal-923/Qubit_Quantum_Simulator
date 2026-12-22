CXX      ?= g++
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra

# make            -> build the `quokka` command
# make test       -> boundary tests of the validator (tests.cpp)
# make cli-test   -> tests of the quokka command itself (test_cli.sh)
# make check      -> both
# make run        -> demo on examples/good_circuit.cpp

all: quokka quokka_main.o quokka_fast

quokka: quokka_cli.cpp errors.hpp
	$(CXX) $(CXXFLAGS) quokka_cli.cpp -o quokka

quokka_fast: quokka_fast.cpp quokka.hpp validator.hpp errors.hpp
	$(CXX) $(CXXFLAGS) quokka_fast.cpp -o quokka_fast

quokka_main.o: main.cpp quokka.hpp quokka_user.hpp validator.hpp errors.hpp
	$(CXX) $(CXXFLAGS) -c main.cpp -o quokka_main.o

quokka_tests: tests.cpp quokka.hpp validator.hpp errors.hpp
	$(CXX) $(CXXFLAGS) tests.cpp -o quokka_tests

test: quokka_tests
	./quokka_tests

cli-test: all
	bash test_cli.sh

check: test cli-test

run: all
	./quokka examples/good_circuit.cpp --qasm

clean:
	rm -f quokka quokka_fast quokka_main.o quokka_tests report.json pasted_circuit_decomposed.cpp examples/*_decomposed.cpp examples/errors/*_decomposed.cpp

.PHONY: all test cli-test check run clean
