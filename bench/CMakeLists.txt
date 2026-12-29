# wvbench, the T8 benchmark. Run bench/scripts/fetch_runtimes.sh first; the tests also need
# python bench/models/prepare.py.
#   cmake -S bench -B bench/out/host && cmake --build bench/out/host && ctest --test-dir bench/out/host
cmake_minimum_required(VERSION 3.22)
project(wvbench CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

set(RUNTIMES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/runtimes)
if(NOT EXISTS ${RUNTIMES}/doctest/doctest.h)  # the last package that the script downloads
  message(FATAL_ERROR "The runtimes are missing. Run bench/scripts/fetch_runtimes.sh first.")
endif()

if(NOT ANDROID)
  set(CMAKE_BUILD_RPATH ${RUNTIMES}/onnxruntime-host/lib)
endif()
find_package(Threads REQUIRED)

add_library(bench STATIC src/backend_ort.cpp ../core/src/istft.cpp ../core/src/ort_session.cpp)
target_include_directories(bench PUBLIC src ../core/src)
# The Android package of ONNX Runtime 1.28.2 has the headers of 1.26, so both builds use those of the host package.
# Nothing links to ONNX Runtime: ort_session.cpp opens the library only when it is used.
target_include_directories(bench SYSTEM PRIVATE ${RUNTIMES}/onnxruntime-host/include ${RUNTIMES}/pocketfft)
target_link_libraries(bench PRIVATE ${CMAKE_DL_LIBS})

add_executable(wvbench src/main.cpp)
target_link_libraries(wvbench PRIVATE bench Threads::Threads)
if(ANDROID)
  # libonnxruntime.so is copied to the tablet next to wvbench. CMake ignores CMAKE_BUILD_RPATH for Android.
  target_link_options(wvbench PRIVATE "LINKER:-rpath,$ORIGIN")
endif()

if(NOT ANDROID)
  enable_testing()
  foreach(name backend cancel)
    add_executable(test_${name} tests/test_${name}.cpp)
    target_include_directories(test_${name} SYSTEM PRIVATE ${RUNTIMES}/doctest)
    target_link_libraries(test_${name} PRIVATE bench Threads::Threads)
    add_test(NAME ${name} COMMAND test_${name})
  endforeach()
  add_dependencies(test_backend wvbench)
  target_compile_definitions(test_backend PRIVATE WVBENCH="$<TARGET_FILE:wvbench>")
  foreach(name backend cancel)
    target_compile_definitions(test_${name} PRIVATE WVBENCH_MODELS="${CMAKE_CURRENT_SOURCE_DIR}/out/models")
  endforeach()
endif()
