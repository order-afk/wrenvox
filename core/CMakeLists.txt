# The core: the words of the text frontend in, audio out. The tests need doctest: run bench/scripts/fetch_runtimes.sh
# first.
#   cmake -S core -B build/core && cmake --build build/core && ctest --test-dir build/core
cmake_minimum_required(VERSION 3.22)
project(wrenvox_core CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

add_subdirectory(../frontend frontend)

add_library(wrenvox_core STATIC src/piper_text.cpp)
target_include_directories(wrenvox_core PUBLIC src PRIVATE ../frontend/src)
target_link_libraries(wrenvox_core PUBLIC wrenvox_frontend)

add_executable(wvsay src/wvsay_main.cpp)
target_link_libraries(wvsay PRIVATE wrenvox_core)

if(NOT ANDROID)
  set(DOCTEST ${CMAKE_CURRENT_SOURCE_DIR}/../bench/third_party/runtimes/doctest)
  if(NOT EXISTS ${DOCTEST}/doctest.h)
    message(FATAL_ERROR "doctest is missing. Run bench/scripts/fetch_runtimes.sh first.")
  endif()
  enable_testing()
  add_executable(test_piper_text tests/test_piper_text.cpp)
  target_include_directories(test_piper_text SYSTEM PRIVATE ${DOCTEST})
  target_compile_definitions(test_piper_text PRIVATE
    DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../frontend/data"
    PIPER_MAP="${CMAKE_CURRENT_SOURCE_DIR}/../tools/piper_map.tsv")
  target_link_libraries(test_piper_text PRIVATE wrenvox_core)
  add_test(NAME piper_text COMMAND test_piper_text)
endif()
