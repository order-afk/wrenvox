#!/usr/bin/env bash
# Runs a step of training/kaggle/run.py on Kaggle, waits for its end and fetches its output into training/out/STEP/.
#
# Usage: training/kaggle_run.sh STEP [--accelerator none|t4] [--max-hours H]
#   --accelerator  none (default) or t4, which is two T4 cards and uses up the weekly GPU hours
#   --max-hours    Kaggle ends the run after this time: more than 0, at most 12, 1 if not given
#
# Needs the Kaggle CLI (pip install kaggle==2.2.6) with a token where it looks for one: see docs/training.md.
# The kernel is private. It clones the public repo at the current commit, so that commit must be on GitHub.
# The exit code is 0 only if the step has finished and its output is here. The output of an earlier run is kept in
# training/out/STEP.1, STEP.2 and so on.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
poll="${WRENVOX_POLL_SECONDS:-60}"
offline_limit=10  # questions in a row without an answer

die() { echo "$*" >&2; exit 1; }
usage() { sed -n '4,6s/^# \{0,1\}//p' "${BASH_SOURCE[0]}" >&2; die "$*"; }

[[ $# -gt 0 ]] || usage "STEP is missing"
step="$1"
shift
accelerator=none max_hours=1
while [[ $# -gt 0 ]]; do
  [[ $# -ge 2 ]] || usage "$1 needs a value"
  case "$1" in
    --accelerator) accelerator="$2" ;;
    --max-hours) max_hours="$2" ;;
    *) usage "unknown option: $1" ;;
  esac
  shift 2
done
# The step and everything that is uploaded are those of the commit, not of the working folder.
run="$(git -C "$root" show HEAD:training/kaggle/run.py)"
metadata="$(git -C "$root" show HEAD:training/kaggle/kernel-metadata.json)"
[[ "$step" =~ ^[a-z0-9-]+$ ]] && grep -q "^    \"$step\": " <<< "$run" || usage "unknown step: $step"
[[ "$accelerator" == none || "$accelerator" == t4 ]] || usage "unknown accelerator: $accelerator"
[[ "$max_hours" =~ ^[0-9]+(\.[0-9]+)?$ ]] || usage "--max-hours is not a number: $max_hours"
timeout="$(LC_ALL=C awk -v hours="$max_hours" 'BEGIN { printf "%.0f", hours * 3600 }')"
((timeout > 0 && timeout <= 12 * 3600)) || usage "--max-hours is not between 0 and 12: $max_hours"

commit="$(git -C "$root" rev-parse HEAD)"
git -C "$root" fetch --quiet origin
on_github=""
while read -r tip _; do
  if git -C "$root" merge-base --is-ancestor "$commit" "$tip" 2> /dev/null; then on_github=1; break; fi
done < <(git -C "$root" ls-remote --heads origin)
[[ "$on_github" ]] || die "commit $commit is not on GitHub. Push it first."
if [[ "$(git -C "$root" status --porcelain)" ]]; then echo "note: changes that are not committed are not in this run"; fi

user="$(kaggle config view | sed -n 's/^- username: //p')" || true
[[ "$user" && "$user" != None ]] || die "the Kaggle CLI finds no token: see docs/training.md"
name="wrenvox-$step"
kernel="$user/$name"
out="$root/training/out/$step"

# state KERNEL: QUEUED, RUNNING, COMPLETE, ERROR, CANCEL_REQUESTED or CANCEL_ACKNOWLEDGED. Fails without an answer.
state() {
  local answer
  answer="$(kaggle kernels status "$1" 2>&1)" || { echo "$answer" >&2; return 1; }
  answer="$(sed -n 's/.* has status "\(KernelWorkerStatus\.\)\{0,1\}\([A-Za-z_]*\)".*/\2/p' <<< "$answer")"
  [[ "$answer" ]] && tr '[:lower:]' '[:upper:]' <<< "$answer"
}

# Kaggle gives the same answer for a kernel that does not exist and for one that it does not show. The list tells.
kernels="$(kaggle kernels list --mine --search "$name" --page-size 100 --csv)" || die "cannot read the list of kernels"
sources="[]"
if grep -qi "^$kernel," <<< "$kernels"; then
  before="$(state "$kernel")" || die "cannot read the state of $kernel"
  case "$before" in
    COMPLETE | ERROR | CANCEL_ACKNOWLEDGED) ;;
    *) die "$kernel is $before and is not started a second time. When it has ended, its output comes with:
  kaggle kernels output $kernel/VERSION -p $out" ;;
  esac
  # So that a kernel can read what its version before has written.
  sources="[\"$kernel\"]"
fi

folder="$(mktemp -d)"
trap 'rm -rf "$folder"' EXIT
sed -e "s|@STEP@|$step|" -e "s|@COMMIT@|$commit|" <<< "$run" > "$folder/run.py"
sed -e "s|@KERNEL@|$kernel|" -e "s|@TITLE@|$name|" -e "s|\"kernel_sources\": \[\]|\"kernel_sources\": $sources|" \
  <<< "$metadata" > "$folder/kernel-metadata.json"
push=(kaggle kernels push -p "$folder" --timeout "$timeout")
if [[ "$accelerator" == t4 ]]; then push+=(--accelerator NvidiaTeslaT4); fi
pushed="$("${push[@]}")" || die "Kaggle did not start the kernel: $pushed"
echo "$pushed"
# With its number, so that no answer is about an older version.
version="$(sed -n 's/^Kernel version \([0-9][0-9]*\) successfully pushed.*/\1/p' <<< "$pushed")"
[[ "$version" ]] || die "the kernel may run, but Kaggle gave no version. Look at https://www.kaggle.com/code/$kernel"
kernel="$kernel/$version"

now="" shown="" offline=0
while true; do
  if now="$(state "$kernel")"; then
    offline=0
    if [[ "$now" != "$shown" ]]; then echo "$(date '+%H:%M:%S') $now"; shown="$now"; fi
    case "$now" in COMPLETE | ERROR | CANCEL_ACKNOWLEDGED) break ;; esac
  else
    offline=$((offline + 1))
    ((offline < offline_limit)) || die "no answer from Kaggle. The run goes on. When it has ended, its output comes with:
  kaggle kernels output $kernel -p $out"
  fi
  sleep "$poll"
done

if [[ -e "$out" ]]; then
  number=1
  while [[ -e "$out.$number" ]]; do number=$((number + 1)); done
  mv "$out" "$out.$number"
fi
mkdir -p "$out"
# A run that has failed can have output too.
kaggle kernels output "$kernel" -p "$out" || die "cannot fetch the output of $kernel, which ended as $now"
echo "$kernel ended as $now. Its output, in $out:"
ls -l "$out"
[[ "$now" == COMPLETE ]] || exit 1
