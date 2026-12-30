cmake_minimum_required(VERSION 3.10)
project(bminor CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_library(bminor_core STATIC
  src/types.cpp src/token.cpp src/diagnostics.cpp src/lexer.cpp src/ast.cpp src/parser.cpp
  src/highlighter.cpp src/symbol_table.cpp src/semantic.cpp src/intellisense.cpp
  src/cfg.cpp src/dataflow.cpp src/callgraph.cpp src/deadcode.cpp)
target_include_directories(bminor_core PUBLIC include)
if(NOT MSVC)
  target_compile_options(bminor_core PRIVATE -Wall -Wextra)
endif()

add_executable(bminor src/main.cpp)
target_link_libraries(bminor bminor_core)

add_executable(run_tests tests/test_main.cpp tests/test_semantic.cpp tests/test_analysis.cpp)
target_link_libraries(run_tests bminor_core)

add_executable(ll1check tools/ll1check.cpp)

enable_testing()
add_test(NAME unit_tests COMMAND run_tests)
