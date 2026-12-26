#!/usr/bin/env bash
# Tests for run_t8.sh. Uses a fake adb and a fake wvbench, so no tablet, NDK or model is needed.
set -u

script="$(cd "$(dirname "$0")/.." && pwd)/scripts/run_t8.sh"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
failures=0

# check NAME COMMAND...: passes if the command succeeds.
check() {
  local name="$1"
  shift
  if "$@"; then
    echo "PASS: $name"
  else
    echo "FAIL: $name"
    failures=$((failures + 1))
  fi
}

# The commands that the tablet has. pkill must not reach the processes of this computer.
mkdir -p "$tmp/bin" "$tmp/device_bin"
cat > "$tmp/device_bin/taskset" <<'FAKE'
#!/bin/sh
export FAKE_MASK="$1"
shift
exec "$@"
FAKE
cat > "$tmp/device_bin/pkill" <<'FAKE'
#!/bin/sh
echo "pkill $*" >> "$FAKE_DIR/pkill.log"
exit 1
FAKE

# "/data/local/tmp" on the tablet is $FAKE_DIR/tmp here. While $FAKE_DIR/offline exists there is no connection.
# FAKE_DROP_AT=N loses the connection in the middle of the Nth measurement.
cat > "$tmp/bin/adb" <<'FAKE'
#!/usr/bin/env bash
offline() { echo "error: no devices/emulators found" >&2; exit 1; }
[[ -e "$FAKE_DIR/offline" ]] && offline
command="$1"
shift
case "$command" in
  push)
    to="${!#}"
    echo "$to" >> "$FAKE_DIR/push.log"
    cp -r "${@:1:$#-1}" "${to/#\/data\/local\/tmp/$FAKE_DIR/tmp}" ;;
  shell)
    # Like the real one, this reads the standard input of its caller.
    cat > /dev/null
    if [[ "$*" == *--backend* ]]; then
      echo x >> "$FAKE_DIR/started.log"
      if [[ "$(wc -l < "$FAKE_DIR/started.log")" -eq "${FAKE_DROP_AT:-0}" ]]; then
        touch "$FAKE_DIR/offline"
        offline
      fi
    fi
    PATH="$FAKE_DEVICE_BIN:$PATH" sh -c "${*//\/data\/local\/tmp/$FAKE_DIR/tmp}" ;;
  *) exit 3 ;;
esac
FAKE

cat > "$tmp/wvbench" <<'FAKE'
#!/bin/sh
here="$(dirname "$0")"
args="$*"
abi=@ABI@
while [ $# -gt 0 ]; do
  case "$1" in
    --backend) backend="$2" ;; --model) model="$2" ;; --threads) threads="$2" ;;
    --mode) mode="$2" ;; --repeat) repeat="$2" ;; --dir) dir="$2" ;;
  esac
  shift 2
done
echo "$abi mask=${FAKE_MASK:-none} $args" | sed 's/ --dir .*//' >> "$FAKE_DIR/measured.log"
row="{\"backend\":\"$backend\",\"model\":\"$model\",\"threads\":$threads,\"abi\":\"$abi\",\"mode\":\"$mode\""
[ -e "$here/libonnxruntime.so" ] || { echo "no libonnxruntime.so next to wvbench" >&2; exit 1; }
ls "$dir/$model"* > /dev/null || exit 1
case "$backend $model $mode" in
  "${FAKE_SIGBUS:-}") kill -BUS $$ ;;
  "${FAKE_SIGBUS_AT_EXIT:-}") echo "$row,\"ok\":true,\"runs\":$repeat}"; kill -BUS $$ ;;
  "${FAKE_NOT_OK:-}") echo "$row,\"ok\":false,\"error\":\"invalid_output\",\"runs\":0}"; exit 1 ;;
  "${FAKE_BROKEN:-}") echo "CANNOT LINK EXECUTABLE" >&2; exit 1 ;;
esac
echo "$row,\"ok\":true,\"error\":null,\"runs\":$repeat}"
FAKE
chmod +x "$tmp/bin/adb" "$tmp/device_bin/"*

# setup ABILIST: a new repo with the files that CI prepares, and a new empty tablet.
setup() {
  repo="$tmp/repo" device="$tmp/device"
  raw="$repo/docs/measurements/t8-raw.jsonl"
  rm -rf "$repo" "$device"
  mkdir -p "$repo/bench/scripts" "$repo/bench/out/models" "$repo/docs/measurements" "$device/tmp"
  cp "$script" "$repo/bench/scripts/" 2> /dev/null
  printf '%s\n' "abilist=$1" "big_cores=2,3" > "$repo/docs/measurements/t8-device.txt"
  local abi model
  for abi in armeabi-v7a arm64-v8a; do
    mkdir "$repo/bench/out/$abi"
    # Not executable: an artifact of GitHub Actions loses the mode of its files.
    sed "s/@ABI@/$abi/" "$tmp/wvbench" > "$repo/bench/out/$abi/wvbench"
    touch "$repo/bench/out/$abi/libonnxruntime.so"
  done
  for model in wv_{s,m,l}_{enc,frame,dec} piper_a piper_b; do
    touch "$repo/bench/out/models/$model.onnx"
    [[ $model == piper_a ]] || touch "$repo/bench/out/models/$model.ncnn."{param,bin}
  done
}

# run [NAME=VALUE...]: runs the script; its output goes to $tmp/output.
run() {
  env "$@" WVBENCH_PAUSE="${pause-0}" FAKE_DIR="$device" FAKE_DEVICE_BIN="$tmp/device_bin" PATH="$tmp/bin:$PATH" \
    bash "$repo/bench/scripts/run_t8.sh" > "$tmp/output" 2>&1 < /dev/null
}

fails() { ! "$@"; }
rows() { [[ -f "$raw" && "$(wc -l < "$raw")" -eq "$1" ]]; }
has_row() { grep -qxF -- "$1" "$raw"; }
has_output() { grep -qF -- "$1" "$tmp/output"; }
rows_are_unique() { [[ -z "$(grep -oE '^.*"mode":"[a-z]+"' "$raw" | sort | uniq -d)" ]]; }
rows_are_json() { python3 -c 'import json, sys; [json.loads(line) for line in open(sys.argv[1])]' "$raw"; }

matrix="$(
  for threads in 1 4; do
    for backend in ort ncnn; do
      for model in wv_s wv_m wv_l piper_b; do echo "$backend $model $threads speed 10"; done
    done
    echo "ort piper $threads speed 5"
  done
  for backend in ort ncnn; do
    for model in wv_s wv_m wv_l; do echo "$backend $model 1 cancel 50"; done
    echo "$backend wv_m 1 stress 500"
  done
)"
total="$(wc -l <<< "$matrix")"  # 26

# The measurements that ran on the tablet, compared with the matrix of the plan.
measured_matrix() {
  local pattern='s/.* --backend (\S+) --model (\S+) --threads (\S+) --mode (\S+) --repeat (\S+)$/\1 \2 \3 \4 \5/'
  diff <(sort <<< "$matrix") <(sed -E "$pattern" "$device/measured.log" | sort)
}
# Big core 2 of "2,3" or core 3: one bit of the mask, and none for the runs with four threads.
single_threads_are_pinned() {
  ! grep -e '--threads 1 ' "$device/measured.log" | grep -qvE ' mask=(4|8) ' &&
    ! grep -e '--threads 4 ' "$device/measured.log" | grep -qv ' mask=none '
}

setup armeabi-v7a,armeabi
check "a complete run succeeds" run
check "it measures the matrix of the plan" measured_matrix
check "it writes one row per measurement" rows "$total"
check "runs with one thread are pinned to one big core" single_threads_are_pinned
check "every push goes to /data/local/tmp/wvbench" fails grep -qv '^/data/local/tmp/wvbench/' "$device/push.log"
check "a wvbench left over from a lost connection is stopped" grep -q wvbench "$device/pkill.log"
cp "$raw" "$tmp/before"
rm "$device/measured.log"
check "a rerun after a complete run succeeds" run
check "and measures nothing" fails test -e "$device/measured.log"
check "and leaves the rows alone" cmp -s "$raw" "$tmp/before"

setup armeabi-v7a,armeabi
check "a crash does not stop the run" run FAKE_SIGBUS="ort wv_s speed"
check "SIGBUS is written as signal 7" has_row \
  '{"backend":"ort","model":"wv_s","threads":1,"abi":"armeabi-v7a","mode":"speed","ok":false,"signal":7}'
check "the measurements after the crash run" rows "$total"
check "every row is JSON" rows_are_json

setup armeabi-v7a,armeabi
run FAKE_SIGBUS_AT_EXIT="ncnn wv_m stress"
check "a crash after the result was printed is a crash" has_row \
  '{"backend":"ncnn","model":"wv_m","threads":1,"abi":"armeabi-v7a","mode":"stress","ok":false,"signal":7}'
check "and gives one row" rows "$total"

setup armeabi-v7a,armeabi
check "a failed measurement does not stop the run" run FAKE_NOT_OK="ncnn wv_s speed"
check "its row is kept as wvbench printed it" has_row \
  '{"backend":"ncnn","model":"wv_s","threads":4,"abi":"armeabi-v7a","mode":"speed","ok":false,"error":"invalid_output","runs":0}'

setup armeabi-v7a,armeabi
check "a lost connection at the 5th measurement stops the run" fails run FAKE_DROP_AT=5
check "and keeps the first 4 rows" rows 4
cp "$raw" "$tmp/before"
rm "$device/offline"
check "the rerun succeeds" run
check "the first 4 rows are unchanged" cmp -s <(head -n 4 "$raw") "$tmp/before"
check "the rerun completes the matrix" rows "$total"
check "no measurement is repeated" rows_are_unique
check "the finished ones did not run again" test "$(wc -l < "$device/measured.log")" -eq "$total"

setup arm64-v8a,armeabi-v7a,armeabi
check "a 64-bit tablet is measured" run
check "with twice as many rows" rows $((2 * total))
check "half of them for each ABI" test "$(grep -c '"abi":"arm64-v8a"' "$raw")" -eq "$total"

setup armeabi-v7a,armeabi
check "wvbench that does not start stops the run" fails run FAKE_BROKEN="ort wv_m speed"
check "without a row for it" rows 1
check "and shows why" has_output "CANNOT LINK EXECUTABLE"

setup arm64-v8a,armeabi-v7a
rm -r "$repo/bench/out/arm64-v8a"
check "a missing build stops the run" fails run
check "and is named" has_output "bench/out/arm64-v8a"
check "before anything is measured" fails test -e "$device/measured.log"

# The state after extracting the bundle of CI, which leaves the Piper voice out.
setup armeabi-v7a,armeabi
rm "$repo/bench/out/models/piper"*
check "missing Piper files stop the run" fails run
check "and are named" has_output "missing: bench/out/models/piper_a.onnx"
check "and the message says how to make them" has_output "python bench/models/prepare.py"
check "before the tablet is touched" test ! -e "$device/push.log" -a ! -e "$device/pkill.log"

setup armeabi-v7a,armeabi
cat > "$tmp/bin/sleep" <<'FAKE'
#!/bin/sh
echo "$1" >> "$FAKE_DIR/sleep.log"
FAKE
chmod +x "$tmp/bin/sleep"
pause='' run
check "it waits 10 seconds by default" test "$(sort -u "$device/sleep.log")" = 10
check "between the measurements only" test "$(wc -l < "$device/sleep.log")" -eq $((total - 1))

echo "$failures failed"
[[ $failures -eq 0 ]]
