#!/usr/bin/env bash
# Tests for t8_phase2.sh. Uses a fake adb, so no tablet, APK or voice is needed.
set -u

script="$(cd "$(dirname "$0")" && pwd)/t8_phase2.sh"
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

# The tablet is the folder $FAKE_DIR: the installed apps, the folder of the voice and the log of crashes. While
# $FAKE_DIR/offline exists there is no connection. T8Test makes six runs: 1 is "cancel", 2 to 6 are "speak".
#   FAKE_DROP_AT=N               loses the connection during run N
#   FAKE_CRASH_AT=N              ends the process during run N, for 0 before the first one and for 7 after the last one
#   FAKE_OK=..., FAKE_ROW=...    change the row of run 1
#   FAKE_NO_RESULT=1             T8Test fails before the first run
#   FAKE_NO_LOG=1                the log cannot be read
#   FAKE_NO_INSTALL=1            the tablet refuses the app
#   FAKE_MODEL=...               another device
mkdir "$tmp/bin"
cat > "$tmp/bin/adb" <<'FAKE'
#!/usr/bin/env bash
offline() { echo "error: no devices/emulators found" >&2; exit 1; }
[[ -e "$FAKE_DIR/offline" ]] && offline
echo "$*" >> "$FAKE_DIR/adb.log"

status() { printf '%s\n' "INSTRUMENTATION_STATUS: $1" "INSTRUMENTATION_STATUS_CODE: 2"; }
crash() {
  cat "$FAKE_DIR/crash_to_come" >> "$FAKE_DIR/crash.log"
  printf '%s\n' "INSTRUMENTATION_RESULT: shortMsg=Process crashed." "INSTRUMENTATION_CODE: 0"
}

# one_run N MODE OK RESULTS [TEXT]: fails if the process has ended.
one_run() {
  local rest
  rest="\"abi\":\"$(< "$FAKE_DIR/app")\",\"threads\":4,\"chunks\":\"48 48 64\""
  rest+=",\"voice\":\"$(< "$FAKE_DIR/voice/voice.tsv")\"${5:+,\"text\":\"$5\"}"
  status "t8_begin={\"mode\":\"$2\",\"ok\":false,\"error\":null,$rest}"
  if [[ "${FAKE_DROP_AT:-}" == "$1" ]]; then
    touch "$FAKE_DIR/offline"
    offline
  fi
  if [[ "${FAKE_CRASH_AT:-}" == "$1" ]]; then
    crash
    return 1
  fi
  echo "{\"mode\":\"$2\",\"ok\":$3,$rest,$4}" >> "$FAKE_DIR/sent"
  status "t8_row=$(tail -n 1 "$FAKE_DIR/sent")"
}

instrument() {
  local good='true,"error":null' n=1 text
  if [[ ! -e "$FAKE_DIR/test_app" ]]; then
    echo "INSTRUMENTATION_FAILED: app.wrenvox.debug.test"
    return
  elif [[ "${FAKE_NO_RESULT:-}" ]]; then
    printf '%s\n' "There was 1 failure:" "java.io.FileNotFoundException"
    return
  elif [[ "${FAKE_CRASH_AT:-}" == 0 ]]; then
    crash
    return
  fi
  # The name of the test. Only with -r is there a line break behind it.
  if [[ "$1" == *" -r "* ]]; then
    printf '%s\n' "INSTRUMENTATION_STATUS: stream=" "app.wrenvox.T8Test:" "INSTRUMENTATION_STATUS_CODE: 1"
  else
    printf '\napp.wrenvox.T8Test:'
  fi
  if [[ "$1" == *T8Test#cancel* ]]; then
    one_run 1 cancel "${FAKE_OK:-$good}" "${FAKE_ROW:-"\"stop_p95_ms\":71.5,\"leftover\":0"}" || return
  elif [[ "$1" == *T8Test#speak* ]]; then
    for text in "Sağa dönün." "İki" "Üç" "Dört" "Beş, altı"; do
      n=$((n + 1))
      one_run "$n" speak "$good" '"longest_gap_ms":812.5' "$text" || return
    done
    if [[ "${FAKE_CRASH_AT:-}" == 7 ]]; then
      crash
      return
    fi
  fi
  printf '\nTime: 3.7\n\nOK (1 test)\n\n'
}

case "$1" in
  install)
    if [[ "${FAKE_NO_INSTALL:-}" ]]; then
      echo "adb: failed to install: INSTALL_FAILED_UPDATE_INCOMPATIBLE" >&2
      exit 1
    fi
    case "${!#}" in
      *androidTest*) touch "$FAKE_DIR/test_app" ;;
      *) cp "${!#}" "$FAKE_DIR/app" ;;
    esac ;;
  push)
    # The app makes the folder. One that adb makes can belong to the wrong user.
    [[ $# -eq 3 && "$3" == /sdcard/Android/data/app.wrenvox.debug/files/voice/ && -d "$FAKE_DIR/voice" ]] || exit 4
    cp -r "$2" "$FAKE_DIR/voice" ;;
  logcat)
    [[ "$*" == *"-b crash"* && ! "${FAKE_NO_LOG:-}" ]] || exit 5
    [[ "$*" == *" -T 12-28 20:15:00.000"* ]] || cat "$FAKE_DIR/old_crash.log"
    cat "$FAKE_DIR/crash.log" ;;
  shell)
    # Like the real one, this reads the standard input of its caller.
    cat > /dev/null
    case "$2" in
      "getprop ro.product.model") echo "${FAKE_MODEL:-KOB2-W09}" ;;
      "date "*) echo "12-28 20:15:00.000" ;;
      "am start "*"app.wrenvox.debug/app.wrenvox.SettingsActivity"*) mkdir -p "$FAKE_DIR/voice" ;;
      "am force-stop app.wrenvox.debug") ;;
      "am instrument "*"; echo exit=\$?")
        instrument "$2"
        echo "exit=0" ;;
      *) exit 3 ;;
    esac ;;
  *) exit 2 ;;
esac
FAKE
chmod +x "$tmp/bin/adb"

native_crash() {
  cat <<'LOG'
--------- beginning of crash
12-28 20:15:07.101  5678  5702 F libc    : Fatal signal 7 (SIGBUS), code 1 (BUS_ADRALN), fault addr 0xd1f2 in tid 5702
12-28 20:15:07.350  5731  5731 F DEBUG   : pid: 5678, tid: 5702, name: SynthThread  >>> app.wrenvox.debug <<<
12-28 20:15:07.350  5731  5731 F DEBUG   : signal 7 (SIGBUS), code 1 (BUS_ADRALN), fault addr 0xd1f2
12-28 20:15:07.350  5731  5731 F DEBUG   :     r0  d1f2a001  r1  00000040  r2  00000000  r3  00000001
LOG
}
java_crash() {  # PROCESS MESSAGE
  cat <<LOG
12-28 20:15:09.000  5678  5702 E AndroidRuntime: FATAL EXCEPTION: SynthThread
12-28 20:15:09.000  5678  5702 E AndroidRuntime: Process: $1, PID: 5678
12-28 20:15:09.000  5678  5702 E AndroidRuntime: java.lang.IllegalStateException: $2
12-28 20:15:09.000  5678  5702 E AndroidRuntime: 	at app.wrenvox.Synthesizer.speak(Synthesizer.kt:43)
LOG
}

apks=android/app/build/outputs/apk
cases=0

# setup [ABILIST [MISSING]]: a new repo with everything that the script needs but the file MISSING, and a new tablet.
setup() {
  cases=$((cases + 1))
  repo="$tmp/repo$cases" device="$tmp/device$cases"
  rows="$repo/docs/measurements/t8-phase2.jsonl"
  local missing="${2:-}" abi
  mkdir -p "$device" "$repo/scripts" "$repo/docs/measurements" "$repo/$apks/debug" "$repo/$apks/androidTest/debug" \
    "$repo/bench/out/voice" "$repo/bench/out/voice-no-noise"
  cp "$script" "$(dirname "$script")/t8_common.sh" "$repo/scripts/" 2> /dev/null
  file() { if [[ "$1" != "$missing" ]]; then printf '%s\n' "${@:2}" > "$repo/$1"; fi; }
  file docs/measurements/t8-device.txt "abilist=${1:-armeabi-v7a,armeabi}" "model=KOB2-W09"
  for abi in armeabi-v7a arm64-v8a x86 x86_64; do file "$apks/debug/app-$abi-debug.apk" "$abi"; done
  file "$apks/androidTest/debug/app-debug-androidTest.apk" test
  file bench/out/voice/voice.tsv piper
  file bench/out/voice-no-noise/voice.tsv piper-no-noise
  java_crash app.wrenvox.debug old > "$device/old_crash.log"
  touch "$device/crash.log" "$device/crash_to_come" "$device/sent"
}

# run [NAME=VALUE...]: runs the script; its output goes to $tmp/output.
run() {
  env "$@" FAKE_DIR="$device" PATH="$tmp/bin:$PATH" bash "$repo/scripts/t8_phase2.sh" > "$tmp/output" 2>&1 < /dev/null
}

fails() { ! "$@"; }
has_rows() { [[ -f "$rows" && "$(wc -l < "$rows")" -eq "$1" ]]; }
has_output() { grep -qF -- "$1" "$tmp/output"; }
# row N TEXT...: line N of the results is TEXT.
row() {
  local text
  text="$(printf '%s' "${@:2}")"
  [[ "$(sed -n "$1p" "$rows")" == "$text" ]]
}
rows_are_as_sent() { cmp -s "$rows" "$device/sent"; }
rows_have() { [[ -s "$rows" ]] && ! grep -qvF -- "$1" "$rows"; }
rows_are_json() { python3 -c 'import json, sys; [json.loads(line) for line in open(sys.argv[1])]' "$rows"; }
normal_voice_is_back() { cmp -s "$device/voice/voice.tsv" "$repo/bench/out/voice/voice.tsv"; }

setup
check "a complete run succeeds, whatever the gaps are" run
check "it writes one row for each run" has_rows 6
check "as T8Test sent them" rows_are_as_sent
check "it measures the APK for the tablet" rows_have '"abi":"armeabi-v7a"'
check "with the voice without noise" rows_have '"voice":"piper-no-noise"'
check "and puts the normal voice back" normal_voice_is_back
check "and ends the app, which could still have the other voice" \
  test "$(tail -n 1 "$device/adb.log")" = "shell am force-stop app.wrenvox.debug"
check "a second run succeeds" run
check "and adds its rows" has_rows 12
check "to those of the first one" rows_are_as_sent

setup arm64-v8a,armeabi-v7a,armeabi
check "a 64-bit tablet is measured" run
check "with its APK" rows_have '"abi":"arm64-v8a"'

setup
check "another device than the T8 stops the run" fails run FAKE_MODEL="Pixel 9"
check "and is named" has_output "Pixel 9"
check "and nothing is installed on it" test ! -e "$device/app"

setup
echo '{"mode":"cancel","from":"an earlier run"}' > "$rows"
check "a lost connection during the 4th run stops the script" fails run FAKE_DROP_AT=4
check "and loses no earlier line" has_rows 4
check "and does not change the first one" row 1 '{"mode":"cancel","from":"an earlier run"}'
check "and keeps the rows of the finished runs" test "$(tail -n 3 "$rows")" = "$(< "$device/sent")"
check "and says so" has_output "lost the connection"
check "and says which voice the tablet has" has_output "The tablet may still have the voice without noise"
mv "$device/offline" "$device/online"
check "the next run succeeds" run
check "and puts the normal voice back" normal_voice_is_back
check "and all lines are there" has_rows 10

setup
native_crash > "$device/crash_to_come"
check "a crash gives exit code 1" fails run FAKE_CRASH_AT=1
check "and a row with the reason from the log of crashes" row 1 \
  '{"mode":"cancel","ok":false,"error":"signal 7 (SIGBUS), code 1 (BUS_ADRALN), fault addr 0xd1f2",' \
  '"abi":"armeabi-v7a","threads":4,"chunks":"48 48 64","voice":"piper-no-noise"}'
check "and the other test runs" has_rows 6
check "and the normal voice is back" normal_voice_is_back

setup
java_crash app.wrenvox.debug 'no "voice" in C:\temp' > "$device/crash_to_come"
check "a crash in Kotlin gives exit code 1" fails run FAKE_CRASH_AT=3
check "and a row with the exception" row 3 \
  '{"mode":"speak","ok":false,"error":"java.lang.IllegalStateException: no \"voice\" in C:\\temp",' \
  '"abi":"armeabi-v7a","threads":4,"chunks":"48 48 64","voice":"piper-no-noise","text":"İki"}'
check "after those of the finished runs" has_rows 3
check "and every row is JSON" rows_are_json

setup
java_crash com.example.other "not ours" > "$device/crash_to_come"
check "a process that ends without a crash gives exit code 1" fails run FAKE_CRASH_AT=1
check "and neither an old crash nor the one of another app is the reason" row 1 \
  '{"mode":"cancel","ok":false,"error":"Process crashed.",' \
  '"abi":"armeabi-v7a","threads":4,"chunks":"48 48 64","voice":"piper-no-noise"}'

setup
native_crash > "$device/crash_to_come"
check "a crash without a log gives exit code 1" fails run FAKE_CRASH_AT=2 FAKE_NO_LOG=1
check "and still a row" row 2 \
  '{"mode":"speak","ok":false,"error":"Process crashed.",' \
  '"abi":"armeabi-v7a","threads":4,"chunks":"48 48 64","voice":"piper-no-noise","text":"Sağa dönün."}'

setup
native_crash > "$device/crash_to_come"
check "a crash before the first run gives exit code 1" fails run FAKE_CRASH_AT=0
check "and a row for each test" has_rows 2
check "with what is known" row 1 \
  '{"mode":"cancel","ok":false,"error":"signal 7 (SIGBUS), code 1 (BUS_ADRALN), fault addr 0xd1f2",' \
  '"abi":"armeabi-v7a","threads":null,"chunks":null,"voice":null}'

setup
native_crash > "$device/crash_to_come"
check "a crash after the last run gives exit code 1" fails run FAKE_CRASH_AT=7
check "and a row of its own" has_rows 7
check "with the same fields" row 7 \
  '{"mode":"speak","ok":false,"error":"signal 7 (SIGBUS), code 1 (BUS_ADRALN), fault addr 0xd1f2",' \
  '"abi":"armeabi-v7a","threads":null,"chunks":null,"voice":null}'

setup
check "a test without a result stops the run" fails run FAKE_NO_RESULT=1
check "and shows why" has_output "java.io.FileNotFoundException"
check "and writes no row" test ! -s "$rows"
check "and puts the normal voice back" normal_voice_is_back

setup
check "stop_p95_ms 100 is good" run FAKE_ROW='"stop_p95_ms":100,"stop_max_ms":230.5,"leftover":0'
check "stop_p95_ms 100.0001 gives exit code 1" fails run FAKE_ROW='"stop_p95_ms":100.0001,"leftover":0'
check "and is named" has_output "stop_p95_ms is 100.0001"
check "one leftover gives exit code 1" fails run FAKE_ROW='"stop_p95_ms":71.5,"stop_max_ms":80,"leftover":1'
check "and is named" has_output "leftover is 1"
check "ok:false gives exit code 1" fails run FAKE_OK='false,"error":"only 149 of 200 stops were measured"' \
  FAKE_ROW='"stop_p95_ms":71.5,"leftover":0'
check "each of these is measured to its end" has_rows 24
check "and its rows are kept" rows_are_as_sent

setup
check "a failed installation stops the run" fails run FAKE_NO_INSTALL=1
check "before the voice is changed" test ! -e "$device/voice"

# lacks FILE HINT: without FILE the script stops and gives the HINT.
lacks() {
  setup armeabi-v7a,armeabi "$1"
  check "without $1 the script stops" fails run
  check "and names it" has_output "missing: $1"
  check "and says how to make it" has_output "$2"
  check "before it uses the tablet" test ! -e "$device/adb.log"
}
lacks "$apks/debug/app-armeabi-v7a-debug.apk" "./gradlew assembleDebug assembleDebugAndroidTest"
lacks "$apks/androidTest/debug/app-debug-androidTest.apk" "./gradlew assembleDebug assembleDebugAndroidTest"
lacks bench/out/voice-no-noise/voice.tsv "tools/prepare_piper_voice.py --out bench/out/voice-no-noise --no-noise"
lacks bench/out/voice/voice.tsv "tools/prepare_piper_voice.py --out bench/out/voice"
lacks docs/measurements/t8-device.txt "scripts/t8_device.sh"

echo "$failures failed"
[[ $failures -eq 0 ]]
