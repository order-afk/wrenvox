# The Turkish text frontend. The tests need doctest: run bench/scripts/fetch_runtimes.sh first.
#   cmake -S frontend -B build && cmake --build build && ctest --test-dir build
# frontend/tests/run_arm32.sh runs them as 32-bit ARM code.
cmake_minimum_required(VERSION 3.22)
project(wrenvox_frontend CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

option(WRENVOX_ARM_TESTS "Build the tests for Android too. They need an emulator: see tests/run_arm32.sh" OFF)

add_library(wrenvox_frontend STATIC src/text.cpp src/numbers.cpp src/tokenizer.cpp src/normalizer.cpp
  src/g2p.cpp src/stress.cpp src/frontend.cpp)
target_include_directories(wrenvox_frontend PUBLIC include PRIVATE src)
# The Python module is a shared library and links this one.
set_target_properties(wrenvox_frontend PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(NOT PROJECT_IS_TOP_LEVEL)
  return()  # core/CMakeLists.txt needs only the library.
endif()

add_executable(wvfront src/wvfront_main.cpp)
target_link_libraries(wvfront PRIVATE wrenvox_frontend)

if(SKBUILD)
  # pip builds the Python package: see python/pyproject.toml.
  find_package(Python REQUIRED COMPONENTS Interpreter Development.Module)
  find_package(pybind11 CONFIG REQUIRED)
  pybind11_add_module(_native python/bindings.cpp)
  target_include_directories(_native PRIVATE src)
  target_link_libraries(_native PRIVATE wrenvox_frontend)
  install(TARGETS _native DESTINATION wrenvox_frontend)
  install(DIRECTORY data DESTINATION wrenvox_frontend FILES_MATCHING PATTERN "*.tsv")
elseif(NOT ANDROID OR WRENVOX_ARM_TESTS)
  set(DOCTEST ${CMAKE_CURRENT_SOURCE_DIR}/../bench/third_party/runtimes/doctest)
  if(NOT EXISTS ${DOCTEST}/doctest.h)
    message(FATAL_ERROR "doctest is missing. Run bench/scripts/fetch_runtimes.sh first.")
  endif()
  enable_testing()
  if(ANDROID)
    # The emulator is too slow for the tests with a time limit.
    set(test_arguments "--test-case-exclude=*linear time*,*less than 100 ms*")
  endif()
  foreach(name text numbers tokenizer normalizer_numbers normalizer_abbreviations g2p stress frontend)
    add_executable(test_${name} tests/test_${name}.cpp)
    target_include_directories(test_${name} PRIVATE src)
    target_include_directories(test_${name} SYSTEM PRIVATE ${DOCTEST})
    target_compile_definitions(test_${name} PRIVATE
      GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden"
      DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
    target_link_libraries(test_${name} PRIVATE wrenvox_frontend)
    add_test(NAME ${name} COMMAND test_${name} ${test_arguments})
  endforeach()
  if(NOT ANDROID)
    add_test(NAME wvfront COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_wvfront.sh
      $<TARGET_FILE:wvfront> ${CMAKE_CURRENT_SOURCE_DIR}/data)
  endif()
endif()
