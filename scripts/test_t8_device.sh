#!/usr/bin/env bash
# Tests for t8_device.sh. Uses a fake adb, so no tablet is needed.
set -u

script="$(cd "$(dirname "$0")" && pwd)/t8_device.sh"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
failures=0

# expect NAME WANT_STATUS WANT_OUTPUT COMMAND...
expect() {
  local name="$1" want_status="$2" want_output="$3" output status
  shift 3
  output="$("$@" 2>&1)"
  status=$?
  if [[ $status -eq $want_status && "$output" == *"$want_output"* ]]; then
    echo "PASS: $name"
  else
    echo "FAIL: $name (exit $status, wanted $want_status; output: $output)"
    failures=$((failures + 1))
  fi
}

cat > "$tmp/full.txt" <<'DATA'
abilist=armeabi-v7a,armeabi
abilist64=
sdk=29
model=KOB2-W09
memtotal_kb=1962772
big_cores=0,1
DATA

expect "complete file with empty abilist64 passes" 0 "" bash "$script" --check "$tmp/full.txt"
for key in abilist abilist64 sdk model memtotal_kb big_cores; do
  grep -v "^$key=" "$tmp/full.txt" > "$tmp/missing.txt"
  expect "missing $key is named" 1 "missing key: $key" bash "$script" --check "$tmp/missing.txt"
done
sed 's/^sdk=.*/sdk=/' "$tmp/full.txt" > "$tmp/empty.txt"
expect "empty sdk is named" 1 "empty key: sdk" bash "$script" --check "$tmp/empty.txt"
expect "file that does not exist fails" 1 "no such file" bash "$script" --check "$tmp/none.txt"

# The fake adb runs the device command locally against a fake sysfs and getprop.
mkdir -p "$tmp/bin" "$tmp/repo/scripts"
cp "$script" "$tmp/repo/scripts/" 2>/dev/null
cat > "$tmp/bin/adb" <<'FAKE'
#!/usr/bin/env bash
[[ "${FAKE_OFFLINE:-}" ]] && { echo "error: no devices/emulators found" >&2; exit 1; }
[[ "$1" == shell ]] || exit 2
case "$2" in
  "getprop ro.product.cpu.abilist") echo "armeabi-v7a,armeabi" ;;
  "getprop ro.product.cpu.abilist64") echo "" ;;
  "getprop ro.build.version.sdk") echo 29 ;;
  "getprop ro.product.model") echo KOB2-W09 ;;
  "cat /proc/meminfo") printf 'MemTotal:        1962772 kB\nMemFree: 5 kB\n' ;;
  *cpuinfo_max_freq*)
    # The highest frequency is not on the first CPU, and cpu10 checks numeric order.
    printf '%s\n' "0 1500000" "1 1500000" "10 2001000" "2 2001000" ;;
  *) exit 3 ;;
esac
FAKE
chmod +x "$tmp/bin/adb"
record="$tmp/repo/docs/measurements/t8-device.txt"

expect "collection succeeds" 0 "" env PATH="$tmp/bin:$PATH" bash "$tmp/repo/scripts/t8_device.sh"
expect "big cores are the fastest CPUs" 0 "big_cores=2,10" cat "$record"
expect "collected file passes the check" 0 "" bash "$script" --check "$record"
expect "lost connection fails" 1 "no devices" \
  env FAKE_OFFLINE=1 PATH="$tmp/bin:$PATH" bash "$tmp/repo/scripts/t8_device.sh"
expect "lost connection keeps the old record" 0 "" bash "$script" --check "$record"

echo "$failures failed"
[[ $failures -eq 0 ]]
