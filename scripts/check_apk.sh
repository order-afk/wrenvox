#!/usr/bin/env bash
# Checks the rules for an APK of Wrenvox (see "Global Constraints" in the Phase 2 plan):
#   - no model
#   - the libraries of one ABI, libwrenvox.so and libonnxruntime.so among them, and not the Java binding of ONNX Runtime
#   - 64-bit libraries are aligned to 16 KB pages
#   - the tables of the text frontend
#   - no permission
#   - resources for tr: otherwise a tablet with Turkish and English gives the app English as its language, and Android's
#     settings then say that the voice does not support it
# Usage: scripts/check_apk.sh APK armeabi-v7a|arm64-v8a|x86|x86_64
# Needs unzip, readelf, and aapt2 from the PATH or from the newest build tools in ANDROID_HOME.
set -euo pipefail

if [[ $# -ne 2 || ! "$2" =~ ^(armeabi-v7a|arm64-v8a|x86|x86_64)$ ]]; then
  echo "usage: $0 APK armeabi-v7a|arm64-v8a|x86|x86_64" >&2
  exit 2
fi
apk="$1"
abi="$2"
[[ -f "$apk" ]] || { echo "$apk does not exist" >&2; exit 1; }
aapt2="$(command -v aapt2 || printf '%s\n' "${ANDROID_HOME:-}"/build-tools/*/aapt2 | sort -V | tail -n 1)"
[[ -x "$aapt2" ]] || { echo "aapt2 is missing: set ANDROID_HOME" >&2; exit 1; }

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

violations=0
report() {
  echo "$1: $2" >&2
  violations=$((violations + 1))
}

files="$(unzip -Z1 "$apk")"
while IFS= read -r file; do
  case "$file" in
    */) ;;  # a folder
    *.onnx) report "model" "$file" ;;
    */libonnxruntime4j_jni.so) report "library that nothing uses" "$file" ;;
    "lib/$abi/"*) ;;
    lib/*) report "not a library for $abi" "$file" ;;
  esac
done <<< "$files"

for file in "lib/$abi/libwrenvox.so" "lib/$abi/libonnxruntime.so" assets/units.tsv; do
  grep -qxF "$file" <<< "$files" || report "missing" "$file"
done

permissions="$("$aapt2" dump permissions "$apk")" || report "aapt2 cannot read" "$apk"
while IFS= read -r line; do
  if [[ "$line" == uses-permission* ]]; then report "permission" "$line"; fi
done <<< "$permissions"

configurations="$("$aapt2" dump configurations "$apk")" || report "aapt2 cannot read" "$apk"
grep -qx tr <<< "$configurations" || report "missing" "resources for tr"

if [[ "$abi" == *64* ]]; then
  while IFS= read -r file; do
    [[ "$file" == "lib/$abi/"*.so ]] || continue
    unzip -p "$apk" "$file" > "$tmp/library.so"
    # The last column of a LOAD segment is its alignment.
    alignments="$(readelf -lW "$tmp/library.so" | awk '$1 == "LOAD" { print $NF }')" || alignments=""
    [[ -n "$alignments" ]] || report "readelf finds no LOAD segment" "$file"
    for alignment in $alignments; do
      if ((alignment < 0x4000)); then
        report "aligned to $alignment and not to 0x4000" "$file"
        break
      fi
    done
  done <<< "$files"
fi

if ((violations > 0)); then
  echo "$apk breaks $violations rule(s)" >&2
  exit 1
fi
echo "$apk: ok"
