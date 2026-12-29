#!/usr/bin/env bash
# Tests for check_apk.sh. The APKs are small ZIP files, and aapt2 and readelf are fakes that print what is in the APK:
# the manifest and the resources are answers of aapt2, and a library is the answer of readelf.
set -u

script="$(cd "$(dirname "$0")" && pwd)/check_apk.sh"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
failures=0
count=0

mkdir "$tmp/bin"
cat > "$tmp/bin/aapt2" << 'FAKE'
#!/usr/bin/env bash
case "$1 $2" in
  "dump permissions") unzip -p "$3" AndroidManifest.xml ;;
  "dump configurations") unzip -p "$3" resources.arsc ;;
  *) exit 1 ;;
esac
FAKE
cat > "$tmp/bin/readelf" << 'FAKE'
#!/usr/bin/env bash
[[ "$1" == -lW ]] || exit 1
cat "$2"
FAKE
chmod +x "$tmp/bin/aapt2" "$tmp/bin/readelf"
export PATH="$tmp/bin:$PATH"

# library ALIGNMENT: what readelf says about a library, with a second segment of this alignment.
library() {
  cat << END

Elf file type is DYN (Shared object file)
Entry point 0x0
There are 4 program headers, starting at offset 64

Program Headers:
  Type           Offset   VirtAddr           PhysAddr           FileSiz  MemSiz   Flg Align
  PHDR           0x000040 0x0000000000000040 0x0000000000000040 0x000230 0x000230 R   0x8
  LOAD           0x000000 0x0000000000000000 0x0000000000000000 0x05b0a4 0x05b0a4 R   0x4000
  LOAD           0x05b0c0 0x000000000005f0c0 0x000000000005f0c0 0x0a3f10 0x0a3f10 R E $1
  GNU_STACK      0x000000 0x0000000000000000 0x0000000000000000 0x000000 0x000000 RW  0x0
END
}

# new_apk ABI: enters a folder with everything that a right APK for ABI has.
new_apk() {
  count=$((count + 1))
  abi="$1"
  mkdir -p "$tmp/apk$count/assets" "$tmp/apk$count/lib/$abi" && cd "$tmp/apk$count" || exit 1
  echo "package: app.wrenvox.debug" > AndroidManifest.xml
  printf 'anydpi-v26\ntr\n' > resources.arsc
  echo x > classes.dex
  echo x > assets/units.tsv
  library 0x4000 > "lib/$abi/libwrenvox.so"
  library 0x4000 > "lib/$abi/libonnxruntime.so"
}

# expect NAME WANT_STATUS WANT_OUTPUT: runs the script on the current folder as an APK.
expect() {
  local name="$1" want_status="$2" want_output="$3" output status
  rm -f "$tmp/app.apk"
  python3 -m zipfile -c "$tmp/app.apk" ./*
  output="$(bash "$script" "$tmp/app.apk" "$abi" 2>&1)"
  status=$?
  if [[ $status -eq $want_status && "$output" == *"$want_output"* ]]; then
    echo "PASS: $name"
  else
    echo "FAIL: $name (exit $status, wanted $want_status; output: $output)"
    failures=$((failures + 1))
  fi
}

for each in armeabi-v7a arm64-v8a x86 x86_64; do
  new_apk "$each"
  expect "a right APK for $each passes" 0 "ok"
done

new_apk arm64-v8a
mkdir -p assets/voice
echo x > assets/voice/decoder.onnx
expect "a model is rejected" 1 "assets/voice/decoder.onnx"

new_apk arm64-v8a
mkdir lib/x86_64
library 0x4000 > lib/x86_64/libwrenvox.so
expect "a library folder of another ABI is rejected" 1 "lib/x86_64/libwrenvox.so"

new_apk arm64-v8a
library 0x4000 > lib/arm64-v8a/libonnxruntime4j_jni.so
expect "the Java binding of ONNX Runtime is rejected" 1 "lib/arm64-v8a/libonnxruntime4j_jni.so"

for name in lib/arm64-v8a/libwrenvox.so lib/arm64-v8a/libonnxruntime.so assets/units.tsv; do
  new_apk arm64-v8a
  rm "$name"
  expect "an APK without $name is rejected" 1 "$name"
done

for element in uses-permission uses-permission-sdk-23; do
  new_apk arm64-v8a
  echo "$element: name='android.permission.INTERNET'" >> AndroidManifest.xml
  expect "$element is rejected" 1 "android.permission.INTERNET"
done

new_apk arm64-v8a
printf 'anydpi-v26\nen\n' > resources.arsc
expect "an APK without Turkish resources is rejected" 1 "resources for tr"

for each in arm64-v8a x86_64; do
  new_apk "$each"
  library 0x1000 > "lib/$each/libonnxruntime.so"
  expect "4 KB alignment is rejected for $each" 1 "lib/$each/libonnxruntime.so"
done

new_apk arm64-v8a
library 0x10000 > lib/arm64-v8a/libwrenvox.so
expect "64 KB alignment passes" 0 "ok"

for each in armeabi-v7a x86; do
  new_apk "$each"
  library 0x1000 > "lib/$each/libonnxruntime.so"
  expect "4 KB alignment passes for $each" 0 "ok"
done

# Neither tool may fail silently: nothing would be checked.
new_apk arm64-v8a
echo "not a library" > lib/arm64-v8a/libwrenvox.so
expect "a library without segments is rejected" 1 "lib/arm64-v8a/libwrenvox.so"

new_apk arm64-v8a
rm AndroidManifest.xml
expect "an APK that aapt2 cannot read is rejected" 1 "aapt2"

new_apk arm64-v8a
echo x > assets/a.onnx
rm assets/units.tsv
expect "every violation is listed (first)" 1 "assets/a.onnx"
expect "every violation is listed (second)" 1 "assets/units.tsv"

new_apk arm64-v8a
abi=mips
expect "an unknown ABI is a usage error" 2 "usage"

cd "$tmp" || exit 1
output="$(bash "$script" "$tmp/missing.apk" arm64-v8a 2>&1)"
status=$?
if [[ $status -eq 1 && "$output" == *"missing.apk"* ]]; then
  echo "PASS: a missing APK fails"
else
  echo "FAIL: a missing APK fails (exit $status; output: $output)"
  failures=$((failures + 1))
fi

echo "$failures failed"
[[ $failures -eq 0 ]]
