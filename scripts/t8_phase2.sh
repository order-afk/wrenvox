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

# shellcheck source=scripts/t8_common.sh
source "$(dirname "$0")/t8_common.sh"
results t8-phase2.jsonl stop_p95_ms=100 leftover=0

# Runs at the end, whatever has happened.
restore_voice() {
  local status=$?
  if ! push_voice "$root/bench/out/voice"; then
    echo "The tablet may still have the voice without noise. Connect it and run this script again." >&2
    status=1
  fi
  exit "$status"
}

need_app
# prepare_piper_voice.py writes this file last.
need bench/out/voice-no-noise/voice.tsv \
  "python tools/prepare_piper_voice.py --out bench/out/voice-no-noise --no-noise"
need bench/out/voice/voice.tsv "python tools/prepare_piper_voice.py --out bench/out/voice"

install_app
trap restore_voice EXIT
push_voice "$root/bench/out/voice-no-noise"
for mode in cancel speak; do measure "$mode"; done
finish
