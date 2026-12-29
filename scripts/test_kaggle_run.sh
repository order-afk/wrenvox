#!/usr/bin/env bash
# Tests for training/kaggle_run.sh. Uses a fake kaggle and a folder in place of GitHub, so neither an account nor a
# connection is needed. The messages of the fake are those of kaggle 2.2.6.
set -u

source="$(cd "$(dirname "$0")/.." && pwd)"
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
    echo "FAIL: $name (output: $(cat "$tmp/output"))"
    failures=$((failures + 1))
  fi
}

# Kaggle is the folder $FAKE_DIR.
#   $FAKE_DIR/version      the last version of the kernel. Without it there is no kernel yet
#   $FAKE_DIR/old_status   the state of that version
#   FAKE_STATES="A B C"    what each question for the state of the new version gives; the last one stays.
#                          "offline" is a lost connection
#   FAKE_NO_ACCOUNT=1      there is no token
#   FAKE_LIST_FAILS=1      the list of the kernels cannot be read
#   FAKE_PUSH_FAILS=1      Kaggle refuses the kernel
#   FAKE_OUTPUT_FAILS=1    the output cannot be fetched
mkdir "$tmp/bin"
cat > "$tmp/bin/kaggle" <<'FAKE'
#!/usr/bin/env bash
echo "$*" >> "$FAKE_DIR/kaggle.log"
version="$(cat "$FAKE_DIR/version" 2> /dev/null)"
denied() { echo "Cannot access kernel '$1' (Permission 'kernels.get' was denied)." >&2; exit 1; }
answer() {
  if [[ "$2" == offline ]]; then echo "ConnectionError: no route to host" >&2; exit 1; fi
  echo "$1 has status \"KernelWorkerStatus.$2\""
}
case "$1 $2" in
  "config view")
    echo "Configuration values from /home/somebody/.kaggle"
    if [[ "${FAKE_NO_ACCOUNT:-}" ]]; then echo "- username: None"; else echo "- username: somebody"; fi
    echo "- path: None" ;;
  "kernels list")
    if [[ "${FAKE_LIST_FAILS:-}" ]]; then exit 1; fi
    echo "ref,title,author,lastRunTime,totalVotes"
    # The search also finds kernels with a similar name.
    echo "somebody/wrenvox-ends-finish-old,wrenvox-ends-finish-old,Somebody,2026-12-29 10:00:00,0"
    if [[ "$version" ]]; then echo "somebody/wrenvox-ends-finish,wrenvox-ends-finish,Somebody,2026-12-29 10:00:00,0"; fi ;;
  "kernels status")
    case "$3" in
      somebody/wrenvox-ends-finish)
        [[ "$version" ]] || denied "$3"
        answer "$3" "$(< "$FAKE_DIR/old_status")" ;;
      "somebody/wrenvox-ends-finish/$version")
        read -r state rest < "$FAKE_DIR/states"
        if [[ "$rest" ]]; then echo "$rest" > "$FAKE_DIR/states"; fi
        answer "$3" "$state" ;;
      *) denied "$3" ;;
    esac ;;
  "kernels push")
    [[ "$3" == -p && -d "$4" ]] || exit 4
    if [[ "${FAKE_PUSH_FAILS:-}" ]]; then echo "Kernel push error: Maximum weekly GPU quota reached" >&2; exit 1; fi
    cp -r "$4" "$FAKE_DIR/pushed"
    version=$((${version:-0} + 1))
    echo "$version" > "$FAKE_DIR/version"
    echo "${FAKE_STATES:-QUEUED RUNNING COMPLETE}" > "$FAKE_DIR/states"
    echo "Kernel version $version successfully pushed.  Please check progress at https://www.kaggle.com/code/x" ;;
  "kernels output")
    [[ "$3" == "somebody/wrenvox-ends-finish/$version" && "$4" == -p ]] || denied "$3"
    if [[ "${FAKE_OUTPUT_FAILS:-}" ]]; then exit 1; fi
    mkdir -p "$5"
    echo "of version $version" > "$5/file.txt" ;;
  *) exit 2 ;;
esac
FAKE
chmod +x "$tmp/bin/kaggle"

export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null
git() { command git -c user.name=test -c user.email=test@example.com -c init.defaultBranch=main "$@"; }

cases=0
# setup: a repo whose commit is on "GitHub", and a Kaggle account without kernels.
setup() {
  cases=$((cases + 1))
  repo="$tmp/repo$cases" kaggle="$tmp/kaggle$cases"
  out="$repo/training/out/ends-finish"
  mkdir -p "$repo/training" "$kaggle"
  cp -R "$source/training/kaggle" "$source/training/kaggle_run.sh" "$repo/training/" 2> /dev/null
  git init -q --bare "$tmp/github$cases"
  git -C "$repo" init -q
  git -C "$repo" remote add origin "$tmp/github$cases"
  echo "training/out/" > "$repo/.gitignore"
  commit
  git -C "$repo" push -q origin HEAD:main
}
commit() {
  git -C "$repo" add -A
  git -C "$repo" commit -q --allow-empty -m "a commit"
}

# run_with "ARGUMENTS" [NAME=VALUE...]: runs the script; its output goes to $tmp/output.
run_with() {
  # shellcheck disable=SC2086  # the arguments are words
  env "${@:2}" FAKE_DIR="$kaggle" WRENVOX_POLL_SECONDS=0 PATH="$tmp/bin:$PATH" \
    bash "$repo/training/kaggle_run.sh" $1 > "$tmp/output" 2>&1 < /dev/null
}
run() { run_with ends-finish "$@"; }

fails() { "$@"; [[ $? -eq 1 ]]; }
has_output() { grep -qF -- "$1" "$tmp/output"; }
asked_for() { grep -qE -- "$1" "$kaggle/kaggle.log"; }
not_pushed() { [[ ! -d "$kaggle/pushed" ]]; }
pushed_once() { [[ "$(grep -c '^kernels push' "$kaggle/kaggle.log")" -eq 1 ]]; }
# setting KEY JSON: the metadata of the pushed kernel.
setting() {
  python3 -c 'import json, sys; sys.exit(json.load(open(sys.argv[1]))[sys.argv[2]] != json.loads(sys.argv[3]))' \
    "$kaggle/pushed/kernel-metadata.json" "$1" "$2"
}

setup
check "a run that completes gives exit code 0" run
check "and its output is there" grep -qx "of version 1" "$out/file.txt"
check "it is one kernel" pushed_once
check "with the name of the step" setting id '"somebody/wrenvox-ends-finish"'
check "and a title that gives the same name" setting title '"wrenvox-ends-finish"'
check "which is private" setting is_private true
check "and may use the internet" setting enable_internet true
check "and has no GPU" setting enable_gpu false
check "nor asks for one" fails asked_for "--accelerator"
check "it ends after one hour" asked_for "^kernels push .* --timeout 3600$"
check "it runs the step" grep -qx 'STEP = "ends-finish"' "$kaggle/pushed/run.py"
check "of the current commit" grep -qx "COMMIT = \"$(git -C "$repo" rev-parse HEAD)\"" "$kaggle/pushed/run.py"
check "nothing else is uploaded" test "$(ls "$kaggle/pushed")" = $'kernel-metadata.json\nrun.py'
check "the first version has nothing before it" setting kernel_sources '[]'
echo COMPLETE > "$kaggle/old_status"
check "a second run succeeds" run
check "and gives the output of the second version" grep -qx "of version 2" "$out/file.txt"
check "and keeps that of the first" grep -rqx "of version 1" "$repo/training/out"

setup
check "a run with T4 cards succeeds" run_with "ends-finish --accelerator t4 --max-hours 2.5"
check "and asks for them" asked_for "^kernels push .* --accelerator NvidiaTeslaT4"
check "and for its time" asked_for "--timeout 9000( |$)"
setup
check "a run with --accelerator none succeeds" run_with "ends-finish --accelerator none"

for state in ERROR CANCEL_ACKNOWLEDGED; do
  setup
  check "$state gives exit code 1" fails run FAKE_STATES="RUNNING $state"
  check "and is named" has_output "$state"
  check "and the output is fetched all the same" grep -qx "of version 1" "$out/file.txt"
done
setup
check "a run that is being cancelled is waited for" fails run FAKE_STATES="CANCEL_REQUESTED CANCEL_ACKNOWLEDGED"
check "until it has ended" has_output CANCEL_ACKNOWLEDGED

for state in QUEUED RUNNING CANCEL_REQUESTED; do
  setup
  echo 3 > "$kaggle/version"
  echo "$state" > "$kaggle/old_status"
  check "a kernel that is $state is not started twice" fails run
  check "and nothing is pushed" not_pushed
  check "and the script says how to get its output" has_output "kaggle kernels output somebody/wrenvox-ends-finish/"
done
for state in COMPLETE ERROR CANCEL_ACKNOWLEDGED; do
  setup
  echo 3 > "$kaggle/version"
  echo "$state" > "$kaggle/old_status"
  check "a kernel that is $state is started again" run
  check "and can read what it wrote before" setting kernel_sources '["somebody/wrenvox-ends-finish"]'
done
setup
echo 3 > "$kaggle/version"
echo offline > "$kaggle/old_status"
check "if the state of an existing kernel is not known, the script stops" fails run
check "and nothing is pushed" not_pushed
setup
check "if it is not known whether the kernel exists, the script stops" fails run FAKE_LIST_FAILS=1
check "and nothing is pushed" not_pushed

setup
check "a short loss of the connection does no harm" run FAKE_STATES="RUNNING offline offline RUNNING COMPLETE"
setup
check "after a long one the script stops" fails run FAKE_STATES="RUNNING offline"
check "and says how to get the output" has_output "kaggle kernels output somebody/wrenvox-ends-finish/1 -p"
setup
check "an output that cannot be fetched gives exit code 1" fails run FAKE_OUTPUT_FAILS=1
setup
check "a kernel that Kaggle refuses gives exit code 1" fails run FAKE_PUSH_FAILS=1
check "with the reason" has_output "Maximum weekly GPU quota reached"
setup
check "without a token the script stops" fails run FAKE_NO_ACCOUNT=1
check "and says so" has_output "token"
check "and nothing is pushed" not_pushed

setup
commit
check "a commit that is not on GitHub is refused" fails run
check "and the script says so" has_output "not on GitHub"
check "before it uses Kaggle" test ! -e "$kaggle/kaggle.log"
git -C "$repo" push -q origin HEAD:refs/heads/another
check "a commit on another branch is accepted" run
setup
old="$(git -C "$repo" rev-parse HEAD)"
commit
git -C "$repo" push -q origin HEAD:main
git -C "$repo" checkout -q "$old"
check "a commit below the end of a branch is accepted" run
setup
echo "# not committed" >> "$repo/training/kaggle/run.py"
check "changes that are not committed do not stop the run" run
check "but the script says that they are not in it" has_output "not committed"
check "and they are not" fails grep -q "not committed" "$kaggle/pushed/run.py"

for arguments in "" "unknown" "ends-finish --accelerator p100" "ends-finish --max-hours 0" "ends-finish --max-hours 12.1" \
  "ends-finish --max-hours x" "ends-finish --max-hours" "ends-finish --other"; do
  setup
  check "'$arguments' is refused" fails run_with "$arguments"
  check "with the usage" has_output "training/kaggle_run.sh STEP"
  check "before it uses Kaggle" test ! -e "$kaggle/kaggle.log"
done

echo "$failures failed"
[[ $failures -eq 0 ]]
