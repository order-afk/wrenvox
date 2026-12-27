#!/usr/bin/env bash
# Tests for the command wvfront. ctest runs them: test_wvfront.sh WVFRONT DATA_DIR
set -u

wvfront="$1"
data="$2"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
failures=0

# expect NAME STATUS INPUT OUTPUT ARGUMENTS...: INPUT and OUTPUT are formats for printf. OUTPUT is compared byte by
# byte. After a failure, the standard error must not be empty. It stays in $tmp/err.
expect() {
  local name="$1" want_status="$2" input="$3" output="$4" status
  shift 4
  # shellcheck disable=SC2059
  printf "$input" > "$tmp/in"
  # shellcheck disable=SC2059
  printf "$output" > "$tmp/want"
  "$wvfront" "$@" < "$tmp/in" > "$tmp/out" 2> "$tmp/err"
  status=$?
  if [[ $status -eq $want_status ]] && cmp -s "$tmp/out" "$tmp/want" &&
    [[ $status -eq 0 && ! -s "$tmp/err" || $status -ne 0 && -s "$tmp/err" ]]; then
    echo "PASS: $name"
  else
    echo "FAIL: $name (exit $status, wanted $want_status; output: $(< "$tmp/out"); error: $(< "$tmp/err"))"
    failures=$((failures + 1))
  fi
}

# expect_error NAME TEXT: checks the standard error of the last command.
expect_error() {
  if grep -qF -- "$2" "$tmp/err"; then
    echo "PASS: $1"
  else
    echo "FAIL: $1 (error: $(< "$tmp/err"))"
    failures=$((failures + 1))
  fi
}

expect "every line has its reading" 0 '200 m sonra\n2. çıkış\nGeldin mi?\n' \
  'iki yüz metre sonra\nikinci çıkış\nGeldin mi?\n' --data "$data"
expect "--ipa prints the phones" 0 '200 m sonra\nGeldin mi?\n' 'icˈi jˈyz mˈetɾe sˈonɾa\nɟeldˈin mˈi?\n' \
  --data "$data" --ipa
expect "the options can have any order" 0 'dağ\n' 'dˈaː\n' --ipa --data "$data"
expect "a line without words is an empty line" 0 '\nbir\n \n👍\niki\n' '\nbir\n\n\niki\n' --data "$data"
expect "Windows line ends" 0 'Geldin mi?\r\n\r\n5 km\r\n' 'Geldin mi?\n\nbeş kilometre\n' --data "$data"
expect "the last line can end without a line break" 0 'bir\n5 km' 'bir\nbeş kilometre\n' --data "$data"
expect "no input, no output" 0 '' '' --data "$data"
expect "a zero byte does not end the line" 0 'bir\0iki\nüç\n' 'bir iki\nüç\n' --data "$data"

for arguments in "" "--ipa" "--data" "--ipa --data" "--data $tmp --help" "--data $tmp extra"; do
  # shellcheck disable=SC2086
  expect "wrong arguments: '$arguments'" 2 'bir\n' '' $arguments
  expect_error "it shows the usage" "usage: wvfront --data DIR [--ipa]"
done

expect "a missing data directory" 1 'bir\n' '' --data "$tmp/missing"
expect_error "it names the file" "$tmp/missing/units.tsv"

if [[ -c /dev/full ]]; then
  if echo bir | "$wvfront" --data "$data" > /dev/full 2> "$tmp/err"; then
    echo "FAIL: a full disk is an error"
    failures=$((failures + 1))
  else
    echo "PASS: a full disk is an error"
  fi
fi

echo "$failures failed"
[[ $failures -eq 0 ]]
