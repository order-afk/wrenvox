#!/usr/bin/env bash
# Runs the measurement matrix of Phase 0 on the connected tablet and adds one JSON line per measurement to
# docs/measurements/t8-raw.jsonl.
#
# Usage: bench/scripts/run_t8.sh
#
# Needs only adb and the files that build_android.sh and prepare.py leave in bench/out. CI publishes them as an
# artifact, except for the Piper voice, which must not be published: make it with prepare.py.
# Measurements that already have a row are skipped, so after a lost connection run it again. To measure everything
# anew, for example with another build, delete t8-raw.jsonl first.
# WVBENCH_PAUSE is the number of seconds between two measurements, in which the tablet cools down (default: 10).
set -euo pipefail

root="$(cd "$(dirname "$0")/../.." && pwd)"
out="$root/bench/out"
device_file="$root/docs/measurements/t8-device.txt"
raw="$root/docs/measurements/t8-raw.jsonl"
remote=/data/local/tmp/wvbench
pause="${WVBENCH_PAUSE:-10}"

die() { echo "$*" >&2; exit 1; }

# stdin is closed off so that adb cannot swallow the caller's input.
device() { adb shell "$1" < /dev/null; }

recorded() { sed -n "s/^$1=//p" "$device_file"; }

# One "backend model threads mode repeats" line per measurement, for one ABI.
matrix() {
  local threads backend model
  for threads in 1 4; do
    for backend in ort ncnn; do
      for model in wv_s wv_m wv_l piper_b; do echo "$backend $model $threads speed 10"; done
    done
    echo "ort piper $threads speed 5"
  done
  for backend in ort ncnn; do
    for model in wv_s wv_m wv_l; do echo "$backend $model 1 cancel 50"; done
  done
  for backend in ort ncnn; do echo "$backend wv_m 1 stress 500"; done
}

# The start of a row, up to the mode. It identifies the measurement, and wvbench prints the same.
row_start() {
  local abi="$1" backend="$2" model="$3" threads="$4" mode="$5"
  printf '{"backend":"%s","model":"%s","threads":%s,"abi":"%s","mode":"%s"' \
    "$backend" "$model" "$threads" "$abi" "$mode"
}

# measure ABI BACKEND MODEL THREADS MODE REPEATS: runs wvbench once and adds its row.
measure() {
  local abi="$1" backend="$2" model="$3" threads="$4" mode="$5" repeats="$6" start pin="" output status row
  start="$(row_start "$abi" "$backend" "$model" "$threads" "$mode")"
  if [[ "$threads" == 1 ]]; then pin="taskset $big_core_mask "; fi

  # The tablet reports the exit code itself. Without that line the connection was lost, whatever adb returned.
  output="$(device "cd $remote/$abi && ${pin}./wvbench --backend $backend --model $model --threads $threads \
--mode $mode --repeat $repeats --dir ../models; echo \"exit=\$?\"" | tr -d '\r')" || true
  status="$(sed -n 's/^exit=//p' <<< "$output")"
  [[ -n "$status" ]] || die "lost the connection to the tablet. Run this script again to continue."

  if ((status > 128)); then
    # Killed by a signal. That is the result, even if wvbench had already printed its row.
    row="$start,\"ok\":false,\"signal\":$((status - 128))}"
  else
    row="$(grep -m1 -F -- "$start" <<< "$output")" || die "wvbench gave no result (exit code $status)"
  fi
  printf '%s\n' "$row" >> "$raw"
  echo "$row"
}

[[ -f "$device_file" ]] || die "no such file: $device_file. Run scripts/t8_device.sh first."
abilist="$(recorded abilist)"
# The last of the big cores, because the first CPU also handles most interrupts.
big_cores="$(recorded big_cores)"
[[ -n "$abilist" && -n "$big_cores" ]] || die "abilist or big_cores is missing in $device_file"
big_core_mask="$(printf '%x' $((1 << ${big_cores##*,})))"

abis=() todo=()
for abi in armeabi-v7a arm64-v8a; do
  [[ ",$abilist," == *",$abi,"* ]] || continue
  abis+=("$abi")
  while read -r backend model threads mode repeats; do
    if ! grep -qsF -- "$(row_start "$abi" "$backend" "$model" "$threads" "$mode")" "$raw"; then
      todo+=("$abi $backend $model $threads $mode $repeats")
    fi
  done < <(matrix)
done
((${#abis[@]} > 0)) || die "wvbench is not built for any ABI of this tablet: $abilist"
if ((${#todo[@]} == 0)); then
  echo "nothing left to measure: $raw is complete"
  exit 0
fi

for abi in "${abis[@]}"; do
  for name in wvbench libonnxruntime.so; do
    [[ -f "$out/$abi/$name" ]] || die "missing: bench/out/$abi/$name"
  done
done
# piper.onnx, the voice before it was split, is not measured.
models=()
for model in wv_{s,m,l}_{enc,frame,dec} piper_a piper_b; do
  for suffix in onnx ncnn.param ncnn.bin; do
    [[ "$model.$suffix" == piper_a.ncnn.* ]] && continue  # is not converted to ncnn
    [[ -f "$out/models/$model.$suffix" ]] || die "missing: bench/out/models/$model.$suffix
Make the models with: python bench/models/prepare.py
It needs the packages in bench/models/requirements.txt. The CI bundle does not contain the Piper voice."
    models+=("$out/models/$model.$suffix")
  done
done

# After a lost connection the old wvbench may still be running, and it would slow down the new ones.
device "pkill -x wvbench; rm -rf $remote && mkdir -p $remote/models" || die "cannot prepare $remote on the tablet"
adb push "${models[@]}" "$remote/models/"
for abi in "${abis[@]}"; do
  device "mkdir $remote/$abi"
  adb push "$out/$abi/wvbench" "$out/$abi/libonnxruntime.so" "$remote/$abi/"
  # Files from an artifact of GitHub Actions have lost their mode.
  device "chmod 755 $remote/$abi/wvbench"
done

for i in "${!todo[@]}"; do
  if ((i > 0)); then sleep "$pause"; fi
  echo "[$((i + 1))/${#todo[@]}] ${todo[i]}" >&2
  read -r abi backend model threads mode repeats <<< "${todo[i]}"
  measure "$abi" "$backend" "$model" "$threads" "$mode" "$repeats"
done
echo "done: $raw"
