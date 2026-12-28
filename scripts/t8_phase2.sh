#!/usr/bin/env bash
# Measures on the connected T8 how fast Wrenvox stops and begins to speak, and adds one JSON line per run to
# docs/measurements/t8-phase2.jsonl. T8Test.kt explains the numbers.
#
# Usage: scripts/t8_phase2.sh
#
# Needs only adb and the files that it names if they are missing. It speaks aloud for a few minutes. Keep the screen of
# the tablet on. In that time the tablet has a voice without noise, and afterwards it gets the normal one back.
# Exit code 1 if stop_p95_ms is over 100, if there was leftover audio, or if a run failed. Every run adds new lines, so
# after a lost connection run it again.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
device_file=docs/measurements/t8-device.txt
rows="$root/docs/measurements/t8-phase2.jsonl"
app=app.wrenvox.debug
max_stop_p95_ms=100

die() { echo "$*" >&2; exit 1; }

# need FILE COMMAND: COMMAND makes FILE.
need() { [[ -f "$root/$1" ]] || die "missing: $1
Make it with: $2"; }

# stdin is closed off so that adb cannot swallow the caller's input.
device() { adb shell "$1" < /dev/null; }

recorded() { sed -n "s/^$1=//p" "$root/$device_file"; }

# push_voice FOLDER: the tablet gets the voice in bench/out/FOLDER. The app is ended before, because it could read a
# file that is only half there, and after, because it keeps the voice that it has loaded.
push_voice() {
  device "am force-stop $app" &&
    adb push "$root/bench/out/$1/." "/sdcard/Android/data/$app/files/voice/" < /dev/null &&
    device "am force-stop $app"
}

# Runs at the end, whatever has happened.
restore_voice() {
  local status=$?
  if ! push_voice voice; then
    echo "The tablet may still have the voice without noise. Connect it and run this script again." >&2
    status=1
  fi
  exit "$status"
}

# value KEY ROW: a number or a word, not a text.
value() { sed -n "s/.*\"$1\":\([^,}]*\).*/\1/p" <<< "$2"; }

# over VALUE LIMIT: false if there is no VALUE.
over() { LC_ALL=C awk -v value="$1" -v limit="$2" 'BEGIN { exit !(value + 0 > limit + 0) }'; }

status=0
# add ROW: adds it to the results at once, and notes whether it misses a target.
add() {
  local stop_p95_ms leftover
  printf '%s\n' "$1" | tee -a "$rows"
  stop_p95_ms="$(value stop_p95_ms "$1")" leftover="$(value leftover "$1")"
  if [[ "$(value ok "$1")" != true ]]; then echo "the run failed" >&2; status=1; fi
  if over "$stop_p95_ms" "$max_stop_p95_ms"; then
    echo "stop_p95_ms is $stop_p95_ms, over the target of $max_stop_p95_ms" >&2
    status=1
  fi
  if over "$leftover" 0; then echo "leftover is $leftover and must be 0" >&2; status=1; fi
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

# measure MODE: runs the test of T8Test with this name and adds its rows. If the process of the app dies, that gives a
# row as well.
measure() {
  local mode="$1" since line has_row="" crash="" ended="" output="" reason unknown begun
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
  done < <(device "am instrument -w -r -e class app.wrenvox.T8Test#$mode \
$app.test/androidx.test.runner.AndroidJUnitRunner; echo exit=\$?")
  [[ "$ended" ]] || die "lost the connection to the tablet. Run this script again."
  if [[ "$crash" ]]; then
    reason="$(crash_reason "$since")" || true  # the row counts more than its reason
    reason="$(sed 's/[\\"]/\\&/g' <<< "${reason:-$crash}" | tr -d '\000-\037')"
    add "${begun/'"error":null'/"\"error\":\"$reason\""}"
  elif [[ ! "$has_row" ]]; then
    die "T8Test#$mode gave no result:
$output"
  fi
}

need "$device_file" "scripts/t8_device.sh"
abi="$(recorded abilist)"
abi="${abi%%,*}"
apks=android/app/build/outputs/apk
for apk in "debug/app-$abi-debug.apk" androidTest/debug/app-debug-androidTest.apk; do
  need "$apks/$apk" "cd android && ./gradlew assembleDebug assembleDebugAndroidTest"
done
# prepare_piper_voice.py writes this file last.
need bench/out/voice-no-noise/voice.tsv \
  "python tools/prepare_piper_voice.py --out bench/out/voice-no-noise --no-noise"
need bench/out/voice/voice.tsv "python tools/prepare_piper_voice.py --out bench/out/voice"

model="$(device 'getprop ro.product.model' | tr -d '\r')"
[[ "$model" == "$(recorded model)" ]] || die "this is a $model and not the $(recorded model) of $device_file"

adb install -r "$root/$apks/debug/app-$abi-debug.apk" < /dev/null
adb install -r "$root/$apks/androidTest/debug/app-debug-androidTest.apk" < /dev/null
# The app makes the folder of the voice when it is opened.
device "am start -W -n $app/app.wrenvox.SettingsActivity"
trap restore_voice EXIT
push_voice voice-no-noise
for mode in cancel speak; do measure "$mode"; done
exit "$status"
