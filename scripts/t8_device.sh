#!/usr/bin/env bash
# Records the identity of the connected T8, or checks an existing record.
#
#   scripts/t8_device.sh               write docs/measurements/t8-device.txt
#   scripts/t8_device.sh --check FILE  exit 1 and name every missing or empty key
set -euo pipefail
shopt -s inherit_errexit  # otherwise a failing adb call inside $(collect) is ignored

keys=(abilist abilist64 sdk model memtotal_kb big_cores)
record="$(cd "$(dirname "$0")/.." && pwd)/docs/measurements/t8-device.txt"

check() {
  local file="$1" key line bad=0
  [[ -f "$file" ]] || { echo "no such file: $file" >&2; return 1; }
  for key in "${keys[@]}"; do
    if ! line="$(grep -m1 "^$key=" "$file")"; then
      echo "missing key: $key" >&2
      bad=1
    elif [[ -z "${line#*=}" && "$key" != abilist64 ]]; then
      # abilist64 is empty on a 32-bit system.
      echo "empty key: $key" >&2
      bad=1
    fi
  done
  return "$bad"
}

# stdin is closed off so that adb cannot swallow the caller's input.
device() { adb shell "$1" < /dev/null | tr -d '\r'; }

collect() {
  local abilist abilist64 sdk model meminfo memtotal_kb freqs big_cores
  abilist="$(device 'getprop ro.product.cpu.abilist')"
  abilist64="$(device 'getprop ro.product.cpu.abilist64')"
  sdk="$(device 'getprop ro.build.version.sdk')"
  model="$(device 'getprop ro.product.model')"
  meminfo="$(device 'cat /proc/meminfo')"
  memtotal_kb="$(awk '$1 == "MemTotal:" { print $2 }' <<< "$meminfo")"

  # One "cpu_number max_khz" line per CPU. An unreadable CPU is an error,
  # because leaving it out could name the wrong big cores.
  freqs="$(device 'for d in /sys/devices/system/cpu/cpu[0-9]*; do
    f=$(cat $d/cpufreq/cpuinfo_max_freq) || exit 1
    echo "${d##*/cpu} $f"
  done')"
  big_cores="$(sort -n <<< "$freqs" | awk '
    $2 > max { max = $2; list = $1; next }
    $2 == max { list = list "," $1 }
    END { print list }')"

  printf '%s\n' "abilist=$abilist" "abilist64=$abilist64" "sdk=$sdk" \
    "model=$model" "memtotal_kb=$memtotal_kb" "big_cores=$big_cores"
}

case "${1:-}" in
  "")
    # Collect everything first, so a lost connection keeps the old record.
    data="$(collect)"
    mkdir -p "$(dirname "$record")"
    printf '%s\n' "$data" > "$record"
    check "$record"
    echo "wrote $record"
    ;;
  --check)
    [[ $# -eq 2 ]] || { echo "usage: $0 [--check FILE]" >&2; exit 2; }
    check "$2"
    ;;
  *)
    echo "usage: $0 [--check FILE]" >&2
    exit 2
    ;;
esac
