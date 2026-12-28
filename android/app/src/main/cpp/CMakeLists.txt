# libwrenvox.so: the core and the JNI layer. Gradle builds it: see app/build.gradle.kts.
cmake_minimum_required(VERSION 3.22)
project(wrenvox_android CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_subdirectory(../../../../../core core)

add_library(wrenvox SHARED jni.cpp)
target_compile_options(wrenvox PRIVATE -Wall -Wextra)
target_link_libraries(wrenvox PRIVATE wrenvox_core android log)
