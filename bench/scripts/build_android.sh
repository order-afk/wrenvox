#!/usr/bin/env bash
# Builds wvbench for the tablet and puts it into bench/out/ABI next to the ONNX Runtime library that it opens.
# Usage: ANDROID_NDK_HOME=... bench/scripts/build_android.sh armeabi-v7a|arm64-v8a
# Run bench/scripts/fetch_runtimes.sh first.
set -euo pipefail

bench="$(cd "$(dirname "$0")/.." && pwd)"
abi="${1:-}"
if [[ $# -ne 1 || ! "$abi" =~ ^(armeabi-v7a|arm64-v8a)$ ]]; then
  echo "usage: $0 armeabi-v7a|arm64-v8a" >&2
  exit 2
fi
toolchain="${ANDROID_NDK_HOME:-}/build/cmake/android.toolchain.cmake"
[[ -f "$toolchain" ]] || { echo "ANDROID_NDK_HOME does not point to an Android NDK" >&2; exit 1; }

build="$bench/out/build-$abi"
cmake -S "$bench" -B "$build" -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-24
cmake --build "$build" --parallel

# wvbench has everything else that it needs inside: the C++ library, OpenMP and ncnn are linked statically.
mkdir -p "$bench/out/$abi"
cp "$build/wvbench" "$bench/third_party/runtimes/onnxruntime-android/jni/$abi/libonnxruntime.so" "$bench/out/$abi/"
file "$bench/out/$abi/wvbench"
