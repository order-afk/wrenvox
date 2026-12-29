# The core: the words of the text frontend in, audio out. Run bench/scripts/fetch_runtimes.sh first. The tests also need
#   python tools/prepare_piper_voice.py --out bench/out/voice-no-noise --no-noise
#   python -m wrenvox_train.export --untrained --out bench/out/wren-untrained
#   python core/tests/write_duration_voice.py --out bench/out/wren-durations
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

set(RUNTIMES ${CMAKE_CURRENT_SOURCE_DIR}/../bench/third_party/runtimes)
if(NOT EXISTS ${RUNTIMES}/doctest/doctest.h)  # the last package that the script downloads
  message(FATAL_ERROR "The runtimes are missing. Run bench/scripts/fetch_runtimes.sh first.")
endif()
if(NOT ANDROID)
  set(CMAKE_BUILD_RPATH ${RUNTIMES}/onnxruntime-host/lib)
endif()

add_subdirectory(../frontend frontend)

add_library(wrenvox_core STATIC src/engine.cpp src/istft.cpp src/ort_session.cpp src/piper_text.cpp
  src/piper_voice.cpp src/voice_table.cpp src/wren_text.cpp src/wren_voice.cpp)
target_include_directories(wrenvox_core PUBLIC include src PRIVATE ../frontend/src)
# As in bench: the headers of the host package for every build, and nothing links to ONNX Runtime.
target_include_directories(wrenvox_core SYSTEM PRIVATE ${RUNTIMES}/onnxruntime-host/include ${RUNTIMES}/pocketfft)
target_link_libraries(wrenvox_core PUBLIC wrenvox_frontend PRIVATE ${CMAKE_DL_LIBS})

add_executable(wvsay src/wvsay_main.cpp)
target_link_libraries(wvsay PRIVATE wrenvox_core)

if(NOT ANDROID)
  find_package(Threads REQUIRED)
  enable_testing()
  foreach(name engine istft piper_text piper_voice wren_text wren_voice)
    add_executable(test_${name} tests/test_${name}.cpp)
    target_include_directories(test_${name} PRIVATE ../bench/tests)  # snr.h
    target_include_directories(test_${name} SYSTEM PRIVATE ${RUNTIMES}/doctest)
    target_compile_definitions(test_${name} PRIVATE DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../frontend/data")
    target_link_libraries(test_${name} PRIVATE wrenvox_core Threads::Threads)
    add_test(NAME ${name} COMMAND test_${name})
  endforeach()
  target_compile_definitions(test_piper_text PRIVATE PIPER_MAP="${CMAKE_CURRENT_SOURCE_DIR}/../tools/piper_map.tsv")
  target_compile_definitions(test_piper_voice PRIVATE
    PIPER_VOICE="${CMAKE_CURRENT_SOURCE_DIR}/../bench/out/voice-no-noise")
  target_compile_definitions(test_wren_voice PRIVATE
    PIPER_VOICE="${CMAKE_CURRENT_SOURCE_DIR}/../bench/out/voice-no-noise"
    WREN_UNTRAINED="${CMAKE_CURRENT_SOURCE_DIR}/../bench/out/wren-untrained"
    WREN_DURATIONS="${CMAKE_CURRENT_SOURCE_DIR}/../bench/out/wren-durations")
endif()
