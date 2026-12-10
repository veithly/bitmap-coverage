CXX ?= c++
CXXFLAGS ?= -O2 -Wall -Wextra -Wpedantic
BIN := build/coverage_test

.PHONY: all check clean
all: $(BIN)

$(BIN): tests/coverage_test.cpp include/saturating_shift_coverage.hpp
	mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++20 -Iinclude $< -o $@

check: $(BIN)
	./$(BIN)

clean:
	rm -rf build
