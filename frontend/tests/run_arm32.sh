#!/usr/bin/env bash
# Runs the tests of the text frontend as 32-bit ARM code, and compares its readings of the golden inputs with the ones
# of the host build.
# Usage: ANDROID_NDK_HOME=... frontend/tests/run_arm32.sh HOST_WVFRONT     (for example build/wvfront)
# Needs doctest: run bench/scripts/fetch_runtimes.sh first. Also needs qemu-arm-static, or qemu-arm if that does not
# exist: Ubuntu 26.04 has only qemu-arm, in the package qemu-user.
# The tests with a time limit are left out, because the emulator is slow.
set -euo pipefail

frontend="$(cd "$(dirname "$0")/.." && pwd)"
if [[ $# -ne 1 ]]; then
  echo "usage: $0 HOST_WVFRONT" >&2
  exit 2
fi
host="$1"
[[ -x "$host" ]] || { echo "$host is not the wvfront of a host build" >&2; exit 1; }
toolchain="${ANDROID_NDK_HOME:-}/build/cmake/android.toolchain.cmake"
[[ -f "$toolchain" ]] || { echo "ANDROID_NDK_HOME does not point to an Android NDK" >&2; exit 1; }
qemu="$(command -v qemu-arm-static || command -v qemu-arm)" ||
  { echo "qemu-arm-static and qemu-arm are missing: install qemu-user" >&2; exit 1; }

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
export TMPDIR="$tmp"  # without it, the C++ library of Android wants /data/local/tmp

build="$frontend/../build/arm32"
cmake -S "$frontend" -B "$build" -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DANDROID_ABI=armeabi-v7a \
  -DANDROID_PLATFORM=android-24 -DCMAKE_EXE_LINKER_FLAGS=-static -DCMAKE_CROSSCOMPILING_EMULATOR="$qemu" \
  -DWRENVOX_ARM_TESTS=ON
cmake --build "$build" --parallel
ctest --test-dir "$build" --parallel "$(nproc)" --no-tests=error --output-on-failure

sed -s -e '/^# /d' -e '/^$/d' -e 's/\t.*//' "$frontend"/tests/golden/*.tsv > "$tmp/input"
lines="$(wc -l < "$tmp/input")"
((lines > 0)) || { echo "no golden inputs" >&2; exit 1; }
for mode in "" --ipa; do
  "$host" --data "$frontend/data" ${mode:+"$mode"} < "$tmp/input" > "$tmp/host"
  "$qemu" "$build/wvfront" --data "$frontend/data" ${mode:+"$mode"} < "$tmp/input" > "$tmp/arm"
  if ! diff -u --label "x86-64" --label "armeabi-v7a" "$tmp/host" "$tmp/arm"; then
    echo "wvfront${mode:+ $mode} reads the golden inputs differently on armeabi-v7a" >&2
    exit 1
  fi
  echo "wvfront${mode:+ $mode}: $lines lines equal on armeabi-v7a"
done
