#!/usr/bin/env bash
# Measures a voice folder on the connected T8 and adds one JSON line per run to docs/measurements/t8-phase3a.jsonl.
# T8Test.kt explains the numbers.
#
# Usage: scripts/t8_voice.sh VOICE_FOLDER
#
# Needs only adb and the files that it names if they are missing. Build both APKs from the commit that is measured. It
# speaks aloud for several minutes, and an untrained voice is noise: turn the volume of the tablet down first. Keep the
# screen of the tablet on. Afterwards the tablet has the voice again that it had before.
# Exit code 1 if a number is over its target, or if a run failed. Every run adds new lines, so after a lost connection
# run it again.
set -euo pipefail

# shellcheck source=scripts/t8_common.sh
source "$(dirname "$0")/t8_common.sh"
results t8-phase3a.jsonl first_audio_ms=200 rtf=0.30 stop_p95_ms=30 peak_mb=100 leftover=0

# The voice that was on the tablet, until the tablet has it again.
saved="$root/bench/out/t8-voice-before"

# save_voice: after a lost connection it is here already, and the tablet has the one that was measured.
save_voice() {
  [[ -d "$saved" ]] && return
  rm -rf "$saved.part"
  mkdir -p "$saved.part"
  device "am force-stop $app"
  adb pull "/sdcard/Android/data/$app/files/voice/." "$saved.part" < /dev/null
  mv "$saved.part" "$saved"
}

# replace_voice FOLDER: as push_voice, but nothing of the other voice stays. The folder itself does, because one that
# adb makes can belong to the wrong user.
replace_voice() {
  device "am force-stop $app" &&
    device "rm -rf /sdcard/Android/data/$app/files/voice/*" &&
    push_voice "$1"
}

# Runs at the end, whatever has happened.
restore_voice() {
  local status=$?
  if replace_voice "$saved"; then
    rm -rf "$saved"
  else
    echo "The tablet may still have the voice from $voice. The one from before is in $saved.
Connect the tablet and run this script again: it puts that one back." >&2
    status=1
  fi
  exit "$status"
}

[[ $# -eq 1 && "$1" ]] || die "usage: scripts/t8_voice.sh VOICE_FOLDER"
voice="${1%/}"
# The export writes this file last.
[[ -f "$voice/voice.tsv" ]] || die "missing: $voice/voice.tsv
Make an untrained voice with: python -m wrenvox_train.export --untrained --out $voice"
need_app
install_app
save_voice
trap restore_voice EXIT
replace_voice "$voice"
measure speak
measure realTimeFactor rtf
measure cancelAndMemory cancel  # its second row is the memory
finish
