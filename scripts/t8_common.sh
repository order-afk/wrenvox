# What t8_phase2.sh and t8_voice.sh share: they measure on the connected T8 and add one JSON line per run to a file in
# docs/measurements/. T8Test.kt explains the numbers. Both source this file, which only defines functions and variables.
# shellcheck shell=bash

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
device_file=docs/measurements/t8-device.txt
apks=android/app/build/outputs/apk
app=app.wrenvox.debug
status=0  # 1 as soon as a run has failed or missed a target

# results FILE KEY=LIMIT...: `measure` adds its rows to docs/measurements/FILE. A number over its LIMIT misses the target.
results() {
  rows="$root/docs/measurements/$1"
  targets=("${@:2}")
}

die() { echo "$*" >&2; exit 1; }

# need FILE COMMAND: COMMAND makes FILE.
need() { [[ -f "$root/$1" ]] || die "missing: $1
Make it with: $2"; }

# stdin is closed off so that adb cannot swallow the caller's input.
device() { adb shell "$1" < /dev/null; }

recorded() { sed -n "s/^$1=//p" "$root/$device_file"; }

# push_voice FOLDER: the tablet gets the voice in FOLDER. The app is ended before, because it could read a file that is
# only half there, and after, because it keeps the voice that it has loaded.
push_voice() {
  device "am force-stop $app" &&
    adb push "$1/." "/sdcard/Android/data/$app/files/voice/" < /dev/null &&
    device "am force-stop $app"
}

# value KEY ROW: a number or a word, not a text.
value() { sed -n "s/.*\"$1\":\([^,}]*\).*/\1/p" <<< "$2"; }

# over VALUE LIMIT: false if there is no VALUE.
over() { LC_ALL=C awk -v value="$1" -v limit="$2" 'BEGIN { exit !(value + 0 > limit + 0) }'; }

# add ROW: adds it to the results at once, and notes whether it misses a target.
add() {
  local target key number
  printf '%s\n' "$1" | tee -a "$rows"
  if [[ "$(value ok "$1")" != true ]]; then echo "the run failed" >&2; status=1; fi
  for target in "${targets[@]}"; do
    key="${target%%=*}"
    number="$(value "$key" "$1")"
    if over "$number" "${target#*=}"; then
      echo "$key is $number, over the target of ${target#*=}" >&2
      status=1
    fi
  done
}

# crash_reason SINCE: why the app crashed after that time of the tablet, from Android's log of crashes. That is the
# signal of a crash in native code or the exception of one in Kotlin. Prints nothing if there is no crash of the app.
crash_reason() {
  adb logcat -d -b crash -T "$1" < /dev/null | tr -d '\r' | awk -v app="$app" '
    index($0, ">>> " app " <<<") { native = 1; next }
    native && match($0, /signal [0-9]+ /) { reason = substr($0, RSTART); native = 0 }
    index($0, "Process: " app ",") { kotlin = 1; next }
    kotlin { reason = $0; sub(/.*AndroidRuntime: /, "", reason); kotlin = 0 }
    END { print reason }'
}

# measure TEST [MODE]: runs this test of T8Test and adds its rows. If the process of the app dies, that gives a row as
# well. MODE is that of the first row, if it is not the name of the test.
measure() {
  local test="$1" mode="${2:-$1}" since line has_row="" crash="" ended="" output="" reason unknown begun
  # What is known while T8Test has not begun a run. It sends the beginning of each row, because the process can die.
  unknown="$(printf '{"mode":"%s","ok":false,"error":null,"abi":"%s","threads":null,"chunks":null,"voice":null}' \
    "$mode" "$abi")"
  begun="$unknown"
  since="$(device "date '+%m-%d %H:%M:%S.000'" | tr -d '\r')"
  while IFS= read -r line; do
    line="${line%$'\r'}"
    case "$line" in
      "INSTRUMENTATION_STATUS: t8_begin="*) begun="${line#*=}" ;;
      "INSTRUMENTATION_STATUS: t8_row="*)
        has_row=1
        begun="$unknown"
        add "${line#*=}" ;;
      "INSTRUMENTATION_RESULT: shortMsg="*) crash="${line#*=}" ;;
      # The tablet reports the end itself. Without that line the connection was lost, whatever adb returned.
      exit=*) ended=1 ;;
      *) output+="$line"$'\n' ;;
    esac
  done < <(device "am instrument -w -r -e class app.wrenvox.T8Test#$test \
$app.test/androidx.test.runner.AndroidJUnitRunner; echo exit=\$?")
  [[ "$ended" ]] || die "lost the connection to the tablet. Run this script again."
  if [[ "$crash" ]]; then
    reason="$(crash_reason "$since")" || true  # the row counts more than its reason
    reason="$(sed 's/[\\"]/\\&/g' <<< "${reason:-$crash}" | tr -d '\000-\037')"
    add "${begun/'"error":null'/"\"error\":\"$reason\""}"
  elif [[ ! "$has_row" ]]; then
    die "T8Test#$test gave no result:
$output"
  fi
}

# need_app: stops if the record of the T8 or an APK is missing. Sets `abi`.
need_app() {
  local apk
  need "$device_file" "scripts/t8_device.sh"
  abi="$(recorded abilist)"
  abi="${abi%%,*}"
  for apk in "debug/app-$abi-debug.apk" androidTest/debug/app-debug-androidTest.apk; do
    need "$apks/$apk" "cd android && ./gradlew assembleDebug assembleDebugAndroidTest"
  done
}

# install_app: installs both APKs on the T8, and on no other device.
install_app() {
  local model
  model="$(device 'getprop ro.product.model' | tr -d '\r')"
  [[ "$model" == "$(recorded model)" ]] || die "this is a $model and not the $(recorded model) of $device_file"
  adb install -r "$root/$apks/debug/app-$abi-debug.apk" < /dev/null
  adb install -r "$root/$apks/androidTest/debug/app-debug-androidTest.apk" < /dev/null
  # The app makes the folder of the voice when it is opened.
  device "am start -W -n $app/app.wrenvox.SettingsActivity"
}

# finish: the end of a script. Exit code 1 if a run has failed or missed a target.
finish() { exit "$status"; }
