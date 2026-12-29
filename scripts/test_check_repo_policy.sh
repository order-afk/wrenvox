#!/usr/bin/env bash
# Tests for check_repo_policy.sh. Every case runs in its own throwaway git repo.
set -u

script="$(cd "$(dirname "$0")" && pwd)/check_repo_policy.sh"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
failures=0
count=0

# new_repo: creates an empty git repo and enters it.
new_repo() {
  count=$((count + 1))
  mkdir "$tmp/repo$count" && cd "$tmp/repo$count" && git init -q .
}

# expect NAME WANT_STATUS WANT_OUTPUT: runs the script on the current repo.
expect() {
  local name="$1" want_status="$2" want_output="$3" output status
  output="$(bash "$script" 2>&1)"
  status=$?
  if [[ $status -eq $want_status && "$output" == *"$want_output"* ]]; then
    echo "PASS: $name"
  else
    echo "FAIL: $name (exit $status, wanted $want_status; output: $output)"
    failures=$((failures + 1))
  fi
}

new_repo
mkdir -p src docs
echo 'int main() {}' > src/main.cpp
echo '# notes on model.onnx' > docs/onnx.md
git add .
expect "source and docs pass" 0 "repo policy ok"

for name in voice.onnx net.param net.bin app.apk app.aab lib.aar libncnn.so.1 libx.so libx.a \
  x.dll weights.pt weights.safetensors runtime.zip runtime.tar.bz2 runtime.tgz clip.flac clip.wav clip.mp3 \
  clip.ogg; do
  new_repo
  mkdir -p deep/dir
  echo x > "deep/dir/$name"
  git add .
  expect "$name is rejected" 1 "deep/dir/$name"
done

new_repo
echo x > "APP Release.APK"
git add .
expect "uppercase extension and spaces are handled" 1 "APP Release.APK"

new_repo
head -c 1048577 /dev/zero > renamed.dat
git add .
expect "file over 1 MiB is rejected" 1 "renamed.dat"

new_repo
head -c 1048576 /dev/zero > limit.dat
git add .
expect "file of exactly 1 MiB passes" 0 "repo policy ok"

new_repo
echo x > ok.txt
echo x > ignored.onnx
echo '*.onnx' > .gitignore
git add .
expect "untracked downloads are allowed" 0 "repo policy ok"

new_repo
git init -q nested
git -C nested -c user.name=t -c user.email=t@example.com commit -q --allow-empty -m x
git add nested 2>/dev/null
expect "nested clone is rejected" 1 "nested"

new_repo
echo x > a.onnx
echo x > b.apk
git add .
expect "every violation is listed (first)" 1 "a.onnx"
expect "every violation is listed (second)" 1 "b.apk"

cd "$tmp" || exit 1
expect "outside a git repo fails" 1 "not a git repository"

echo "$failures failed"
[[ $failures -eq 0 ]]
