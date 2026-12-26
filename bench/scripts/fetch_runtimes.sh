#!/usr/bin/env bash
# Downloads the runtimes and the two header-only libraries, and verifies their SHA-256.
# Usage: bench/scripts/fetch_runtimes.sh [OUT_DIR]   (default: bench/third_party/runtimes)
# A package that is already there with the pinned checksum is not downloaded again.
set -euo pipefail

out="${1:-$(cd "$(dirname "$0")/.." && pwd)/third_party/runtimes}"
mkdir -p "$out"
tmp="$(mktemp -d "$out/.tmp.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT

# fetch NAME URL SHA256 [TOP_FOLDER_OF_THE_ZIP]: puts the package into OUT_DIR/NAME.
fetch() {
  local name="$1" url="$2" sha256="$3" unpacked="$tmp/$1${4:+/$4}" file="$tmp/${2##*/}" actual
  if [[ -f "$out/$name/.sha256" && "$(< "$out/$name/.sha256")" == "$sha256" ]]; then
    return
  fi
  echo "downloading $url"
  curl -fsSL --retry 3 -o "$file" "$url"
  actual="$(sha256sum "$file" | cut -d' ' -f1)"
  if [[ "$actual" != "$sha256" ]]; then
    echo "SHA-256 of $url is $actual, expected $sha256" >&2
    exit 1
  fi
  mkdir "$tmp/$name"
  if [[ "$file" == *.zip ]]; then
    unzip -q "$file" -d "$tmp/$name"
  else
    cp "$file" "$tmp/$name/"
  fi
  echo "$sha256" > "$unpacked/.sha256"
  rm -rf "${out:?}/$name"
  mv "$unpacked" "$out/$name"
}

ort=https://github.com/csukuangfj/onnxruntime-libs/releases/download/v1.28.2
fetch onnxruntime-android "$ort/onnxruntime-android-1.28.2.zip" \
  01518867f78241138b6aa25925802e843a4fa9085af8d303d49e35bbb52aff4d
fetch onnxruntime-host "$ort/onnxruntime-linux-x64-glibc2_17-Release-1.28.2.zip" \
  c4f8994d56191d9d2c92a961b39fe790459f2c5d155f912b239506ea31359534 \
  onnxruntime-linux-x64-glibc2_17-Release-1.28.2

ncnn=https://github.com/Tencent/ncnn/releases/download/20261020
fetch ncnn-android "$ncnn/ncnn-20261020-android.zip" \
  62a9edb493ceb42a5c9cbf2d3a79b3f44bff06c625134ffb64d183dcc42c25fc \
  ncnn-20261020-android
fetch ncnn-host "$ncnn/ncnn-20261020-ubuntu-2204-shared.zip" \
  d3152bf1bc0003b41f7cc8f50636df4fa28c87e63afaa21122e5f4bf759f50ca \
  ncnn-20261020-ubuntu-2204-shared

# pocketfft has no releases: this is a commit of its "cpp" branch.
fetch pocketfft \
  https://raw.githubusercontent.com/mreineck/pocketfft/2b80f5e8f323e5c5f5aa8f4f579265d9c364728d/pocketfft_hdronly.h \
  c24d4e4ad1bc3a4b58fe658b90f3675588d5cb73787fb728e439fa1135c1fe5d
# doctest v2.5.3
fetch doctest \
  https://raw.githubusercontent.com/doctest/doctest/2d0a9359a60c51affe2a9bebb1be1dca47868151/doctest/doctest.h \
  cfd518a3ef90f67e1f3ba514df23fb3627437de1a2feeba78cf5062a40021421
