#!/usr/bin/env bash
# Fails if git tracks something that must not be in the repo:
#   - models, prebuilt libraries, app packages, archives and sound clips (see "Global Constraints" in CLAUDE.md)
#   - any file over 1 MiB, which also catches a renamed model or library
#   - a nested git clone
# Reads the git index, so untracked downloads in the working folder are fine.
set -euo pipefail

max_bytes=$((1024 * 1024))
forbidden='\.(onnx|param|bin|pt|pth|ckpt|safetensors|tflite|so|so\.[0-9.]+|a|dll|dylib|apk|aab|aar|zip|7z|tar|tgz|tbz2|gz|bz2|xz|flac|wav|mp3|ogg)$'

root="$(git rev-parse --show-toplevel 2> /dev/null)" || { echo "not a git repository" >&2; exit 1; }
cd "$root"

violations=0
report() {
  echo "$1: $2" >&2
  violations=$((violations + 1))
}

shopt -s nocasematch
while IFS= read -r -d '' entry; do
  # Entry format: "<mode> <object> <stage>\t<path>"
  path="${entry#*$'\t'}"
  read -r mode object _ <<< "${entry%%$'\t'*}"
  if [[ "$mode" == 160000 ]]; then
    report "nested git repository" "$path"
  elif [[ "$path" =~ $forbidden ]]; then
    report "forbidden file type" "$path"
  elif (($(git cat-file -s "$object") > max_bytes)); then
    report "larger than 1 MiB" "$path"
  fi
done < <(git ls-files --stage -z)

if ((violations > 0)); then
  echo "$violations file(s) break the repo policy" >&2
  exit 1
fi
echo "repo policy ok"
