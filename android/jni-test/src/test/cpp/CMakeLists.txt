# libwrenvox.so for this computer, and wvsay to compare its audio with. Gradle builds them: see jni-test/build.gradle.kts.
cmake_minimum_required(VERSION 3.24)
project(wrenvox_jni_test CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)  # the core becomes a part of a shared library

find_package(JNI REQUIRED COMPONENTS JVM)
set(REPO ${CMAKE_CURRENT_SOURCE_DIR}/../../../../..)
add_subdirectory(${REPO}/core core)

add_library(wrenvox SHARED ${REPO}/android/app/src/main/cpp/jni.cpp fake_android.cpp)
target_compile_options(wrenvox PRIVATE -Wall -Wextra)
target_include_directories(wrenvox PRIVATE .)  # the headers of Android
target_link_libraries(wrenvox PRIVATE wrenvox_core JNI::JNI)
# Where the core finds libonnxruntime.so.
set_target_properties(wrenvox PROPERTIES BUILD_RPATH ${REPO}/bench/third_party/runtimes/onnxruntime-host/lib)
