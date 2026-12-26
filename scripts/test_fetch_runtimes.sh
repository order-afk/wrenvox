#!/usr/bin/env bash
# Tests for bench/scripts/fetch_runtimes.sh. A fake curl serves a small zip, so nothing is downloaded.
set -u

script="$(cd "$(dirname "$0")/.." && pwd)/bench/scripts/fetch_runtimes.sh"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
failures=0

check() {
  local name="$1"
  shift
  if "$@"; then
    echo "PASS: $name"
  else
    echo "FAIL: $name (output: $(cat "$tmp/output"))"
    failures=$((failures + 1))
  fi
}

# One zip stands in for every package, so it has the top folder of each of them.
for folder in onnxruntime-linux-x64-glibc2_17-Release-1.28.2 ncnn-20261020-android ncnn-20261020-ubuntu-2204-shared; do
  mkdir -p "$tmp/zip/$folder"
  echo "$folder" > "$tmp/zip/$folder/file"
done
(cd "$tmp/zip" && python3 -m zipfile -c "$tmp/package.zip" ./*)

mkdir "$tmp/bin"
cat > "$tmp/bin/curl" << EOF
#!/usr/bin/env bash
echo "\$*" >> "$tmp/curl.log"
while [[ \$# -gt 0 ]]; do
  if [[ "\$1" == -o ]]; then cp "$tmp/package.zip" "\$2"; fi
  shift
done
EOF
chmod +x "$tmp/bin/curl"
export PATH="$tmp/bin:$PATH"

# The real script with the checksum of the fake package in place of every pinned one.
pin="$(sha256sum "$tmp/package.zip" | cut -d' ' -f1)"
sed -E "s/[0-9a-f]{64}/$pin/" "$script" > "$tmp/pinned.sh"

# run SCRIPT OUT_DIR: sets status and downloads, the number of curl calls.
run() {
  : > "$tmp/curl.log"
  bash "$1" "$2" > "$tmp/output" 2>&1
  status=$?
  downloads=$(wc -l < "$tmp/curl.log")
}

run "$script" "$tmp/bad"
check "a wrong checksum fails" test "$status" -eq 1
check "the message names the checksum" grep -q "SHA-256" "$tmp/output"
check "nothing is kept from a wrong download" test -z "$(ls -A "$tmp/bad")"

run "$tmp/pinned.sh" "$tmp/good"
check "right checksums pass" test "$status" -eq 0
check "every package was downloaded" test "$downloads" -eq 6
check "the top folder of a zip is removed" test -f "$tmp/good/ncnn-host/file"
check "a header is copied as it is" test -f "$tmp/good/pocketfft/pocketfft_hdronly.h"

run "$tmp/pinned.sh" "$tmp/good"
check "a second run downloads nothing" test "$status-$downloads" = 0-0

echo old > "$tmp/good/ncnn-host/.sha256"
run "$tmp/pinned.sh" "$tmp/good"
check "a changed pin downloads that package again" test "$status-$downloads" = 0-1

exit "$((failures > 0))"
