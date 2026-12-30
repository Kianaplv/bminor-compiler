CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic -Iinclude -MMD -MP
LIB_SRC  := src/types.cpp src/token.cpp src/diagnostics.cpp src/lexer.cpp src/ast.cpp src/parser.cpp src/highlighter.cpp \
            src/symbol_table.cpp src/semantic.cpp src/intellisense.cpp \
            src/cfg.cpp src/dataflow.cpp src/callgraph.cpp src/deadcode.cpp
LIB_OBJ  := $(LIB_SRC:src/%.cpp=build/%.o)

all: bminor

build/%.o: src/%.cpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

bminor: $(LIB_OBJ) build/main.o
	$(CXX) $(CXXFLAGS) $^ -o $@

build/test_%.o: tests/test_%.cpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

run_tests: $(LIB_OBJ) build/test_main.o build/test_semantic.o build/test_analysis.o
	$(CXX) $(CXXFLAGS) $^ -o $@

ll1check: tools/ll1check.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

test: run_tests
	./run_tests

clean:
	rm -rf build bminor run_tests ll1check ll1check.d

-include $(wildcard build/*.d)

.PHONY: all test clean
