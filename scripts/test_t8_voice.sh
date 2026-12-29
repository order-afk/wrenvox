#!/usr/bin/env bash
# Tests for t8_voice.sh. Uses a fake adb, so no tablet, APK or voice is needed. What t8_voice.sh shares with
# t8_phase2.sh, such as the rows of a crash, has its tests in test_t8_phase2.sh.
set -u

scripts="$(cd "$(dirname "$0")" && pwd)"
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

# The tablet is the folder $FAKE_DIR. While $FAKE_DIR/offline exists there is no connection.
#   FAKE_FIRST="A B C D E"       first_audio_ms of the five sentences
#   FAKE_RTF, FAKE_STOP, FAKE_LEFTOVER, FAKE_PEAK=...    the other numbers with a target
#   FAKE_FAILED=MODE             the row of this mode has ok:false
#   FAKE_DROP_IN=TEST            loses the connection when this test of T8Test begins
#   FAKE_NO_PULL=1               the voice of the tablet cannot be read; a part of it arrives
#   FAKE_MODEL=...               another device
mkdir "$tmp/bin"
cat > "$tmp/bin/adb" <<'FAKE'
#!/usr/bin/env bash
offline() { echo "error: no devices/emulators found" >&2; exit 1; }
[[ -e "$FAKE_DIR/offline" ]] && offline
echo "$*" >> "$FAKE_DIR/adb.log"
remote=/sdcard/Android/data/app.wrenvox.debug/files/voice

row() {  # MODE NUMBERS
  local ok=true
  if [[ "${FAKE_FAILED:-}" == "$1" ]]; then ok=false; fi
  echo "{\"mode\":\"$1\",\"ok\":$ok,\"error\":null,\"voice\":\"$(< "$FAKE_DIR/voice/voice.tsv")\",$2}" >> "$FAKE_DIR/sent"
  printf '%s\n' "INSTRUMENTATION_STATUS: t8_row=$(tail -n 1 "$FAKE_DIR/sent")" "INSTRUMENTATION_STATUS_CODE: 2"
}

instrument() {  # TEST
  ls "$FAKE_DIR/voice" > "$FAKE_DIR/measured_files"
  if [[ "${FAKE_DROP_IN:-}" == "$1" ]]; then
    touch "$FAKE_DIR/offline"
    offline
  fi
  case "$1" in
    speak) for first in ${FAKE_FIRST:-78 143 137 198 155}; do row speak "\"first_audio_ms\":$first"; done ;;
    realTimeFactor) row rtf "\"rtf\":${FAKE_RTF:-0.21}" ;;
    cancelAndMemory)
      row cancel "\"stop_p95_ms\":${FAKE_STOP:-16.3},\"leftover\":${FAKE_LEFTOVER:-0}"
      row memory "\"base_mb\":21.5,\"peak_mb\":${FAKE_PEAK:-60.5},\"peak_rss_mb\":130" ;;
  esac
}

case "$1" in
  install) ;;
  push)
    [[ $# -eq 3 && "$3" == "$remote/" && -d "$FAKE_DIR/voice" ]] || exit 4
    cp -r "$2" "$FAKE_DIR/voice" ;;
  pull)
    [[ $# -eq 3 && "$2" == "$remote/." && -d "$3" ]] || exit 4
    if [[ "${FAKE_NO_PULL:-}" ]]; then
      echo half > "$3/voice.tsv"
      exit 1
    fi
    cp -r "$FAKE_DIR/voice/." "$3" ;;
  shell)
    # Like the real one, this reads the standard input of its caller.
    cat > /dev/null
    case "$2" in
      "getprop ro.product.model") echo "${FAKE_MODEL:-KOB2-W09}" ;;
      "date "*) echo "12-29 20:15:00.000" ;;
      "am start "*"app.wrenvox.debug/app.wrenvox.SettingsActivity"*) mkdir -p "$FAKE_DIR/voice" ;;
      "am force-stop app.wrenvox.debug") ;;
      "rm -rf $remote/*") rm -rf "$FAKE_DIR"/voice/* ;;
      "am instrument "*"; echo exit=\$?")
        test="${2#*T8Test#}"
        instrument "${test%% *}"
        echo "exit=0" ;;
      *) exit 3 ;;
    esac ;;
  *) exit 2 ;;
esac
FAKE
chmod +x "$tmp/bin/adb"

apks=android/app/build/outputs/apk
cases=0

# setup [MISSING]: a new repo with everything that the script needs but the file MISSING, and a new tablet with a voice
# that is nowhere else.
setup() {
  cases=$((cases + 1))
  repo="$tmp/repo$cases" device="$tmp/device$cases"
  rows="$repo/docs/measurements/t8-phase3a.jsonl"
  mkdir -p "$device/voice" "$repo/scripts" "$repo/docs/measurements" "$repo/$apks/debug" \
    "$repo/$apks/androidTest/debug" "$repo/bench/out/ours"
  cp "$scripts/t8_voice.sh" "$scripts/t8_common.sh" "$repo/scripts/" 2> /dev/null
  printf '%s\n' "abilist=armeabi-v7a,armeabi" "model=KOB2-W09" > "$repo/docs/measurements/t8-device.txt"
  touch "$repo/$apks/debug/app-armeabi-v7a-debug.apk" "$repo/$apks/androidTest/debug/app-debug-androidTest.apk"
  echo wren1 > "$repo/bench/out/ours/voice.tsv"
  touch "$repo/bench/out/ours/encoder.onnx"
  echo "the owner's" > "$device/voice/voice.tsv"
  touch "$device/voice/acoustic.onnx" "$device/sent"
  cp -R "$device/voice" "$device/voice_before"
  if [[ "${1:-}" ]]; then rm "${repo:?}/$1"; fi
}

# run_with ARGUMENTS [NAME=VALUE...]: runs the script in the folder of the repo; its output goes to $tmp/output.
run_with() {
  (cd "$repo" && env "${@:2}" FAKE_DIR="$device" PATH="$tmp/bin:$PATH" bash -c "scripts/t8_voice.sh $1") \
    > "$tmp/output" 2>&1 < /dev/null
}
run() { run_with bench/out/ours "$@"; }

fails() { ! "$@"; }
has_output() { grep -qF -- "$1" "$tmp/output"; }
has_rows() { [[ -f "$rows" && "$(wc -l < "$rows")" -eq "$1" ]]; }
rows_are_as_sent() { cmp -s "$rows" "$device/sent"; }
rows_have() { [[ -s "$rows" ]] && ! grep -qvF -- "$1" "$rows"; }
old_voice_is_back() { diff -r "$device/voice" "$device/voice_before" > /dev/null; }

setup
check "a voice that meets every target gives exit code 0" run
check "with one row for each run" has_rows 8
check "as T8Test sent them" rows_are_as_sent
check "of the voice in the folder" rows_have '"voice":"wren1"'
check "without files of the voice before" test "$(< "$device/measured_files")" = $'encoder.onnx\nvoice.tsv'
check "the last row is the memory" grep -q '"mode":"memory"' <(tail -n 1 "$rows")
check "the voice that was on the tablet is there again" old_voice_is_back
check "and the app is ended, which could still have the other one" \
  test "$(tail -n 1 "$device/adb.log")" = "shell am force-stop app.wrenvox.debug"
check "a folder with a slash and an absolute path is measured too" run_with "$repo/bench/out/ours/"
check "and its rows are added" has_rows 16
check "to those of the first run" rows_are_as_sent

setup
rm "$device"/voice/* "$device"/voice_before/*
check "a tablet without a voice is measured" run
check "and has none afterwards" old_voice_is_back

# target ROWS NAME=GOOD NAME=BAD MESSAGE
target() {
  setup
  check "$1 is good" run "$1"
  check "$2 gives exit code 1" fails run "$2"
  check "and is named" has_output "$3"
  check "and everything is measured" has_rows 16
  check "and the old voice is back" old_voice_is_back
}
target FAKE_FIRST="200 200 200 200 200" FAKE_FIRST="200.0001 9 9 9 9" "first_audio_ms is 200.0001"
target FAKE_FIRST="9 9 9 200 9" FAKE_FIRST="9 9 9 200.0001 9" "first_audio_ms is 200.0001"
target FAKE_FIRST="9 9 9 9 200" FAKE_FIRST="9 9 9 9 1000" "first_audio_ms is 1000"
target FAKE_RTF=0.30 FAKE_RTF=0.3001 "rtf is 0.3001"
target FAKE_STOP=30 FAKE_STOP=30.0001 "stop_p95_ms is 30.0001"
target FAKE_PEAK=100 FAKE_PEAK=100.0001 "peak_mb is 100.0001"
target FAKE_LEFTOVER=0 FAKE_LEFTOVER=1 "leftover is 1"
for mode in speak rtf cancel memory; do
  target FAKE_FAILED=none FAKE_FAILED="$mode" "the run failed"
done

setup
check "a lost connection stops the script" fails run FAKE_DROP_IN=realTimeFactor
check "and keeps the finished rows" has_rows 5
check "and says so" has_output "lost the connection"
check "and says which voice the tablet has" has_output "The tablet may still have the voice from bench/out/ours"
rm "$device/offline"
check "the next run succeeds" run
check "and puts back the voice from before the first one" old_voice_is_back
check "and the one after that" run
check "does too" old_voice_is_back
echo "a new one" | tee "$device/voice/voice.tsv" > "$device/voice_before/voice.tsv"
check "a voice that the tablet got since then is measured around" run
check "and is not replaced by the old one" old_voice_is_back

setup
check "if the voice of the tablet cannot be saved, the script stops" fails run FAKE_NO_PULL=1
check "and leaves it there" old_voice_is_back
check "and measures nothing" test ! -s "$rows"
check "the next run succeeds" run
check "and does not take the part for the whole" old_voice_is_back

setup
check "another device than the T8 stops the run" fails run FAKE_MODEL="Pixel 9"
check "and is named" has_output "Pixel 9"
check "and keeps its voice" old_voice_is_back

setup
check "without a folder the script stops" fails run_with ""
check "and shows how to use it" has_output "scripts/t8_voice.sh VOICE_FOLDER"
check "before it uses the tablet" test ! -e "$device/adb.log"

# lacks FILE HINT: without FILE the script stops and gives the HINT.
lacks() {
  setup "$1"
  check "without $1 the script stops" fails run
  check "and names it" has_output "missing: $1"
  check "and says how to make it" has_output "$2"
  check "before it uses the tablet" test ! -e "$device/adb.log"
}
lacks bench/out/ours/voice.tsv "python -m wrenvox_train.export"
lacks "$apks/debug/app-armeabi-v7a-debug.apk" "./gradlew assembleDebug assembleDebugAndroidTest"
lacks "$apks/androidTest/debug/app-debug-androidTest.apk" "./gradlew assembleDebug assembleDebugAndroidTest"
lacks docs/measurements/t8-device.txt "scripts/t8_device.sh"

echo "$failures failed"
[[ $failures -eq 0 ]]
