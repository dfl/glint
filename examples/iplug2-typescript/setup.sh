#!/usr/bin/env bash
# Fetch iPlug2 (a pinned commit, with patches/) and its VST3 and CLAP SDKs into
# deps/. Safe to run again. On Windows: from Git Bash.
set -euo pipefail
cd "$(dirname "$0")"

COMMIT=04619fa22e87946e4a01a95dff5b0c7fb4d91f2b
DIR=deps/iPlug2

[ -d "$DIR/.git" ] || { git init -q "$DIR"; git -C "$DIR" remote add origin https://github.com/iPlug2/iPlug2.git; }
if [ "$(git -C "$DIR" rev-parse -q --verify HEAD || true)" != "$COMMIT" ]; then
  git -C "$DIR" fetch -q --depth 1 origin "$COMMIT"
  git -C "$DIR" checkout -q FETCH_HEAD
fi
for patch in patches/*.patch; do
  git -C "$DIR" apply --reverse --check "$PWD/$patch" 2>/dev/null || git -C "$DIR" apply "$PWD/$patch"
done
cd "$DIR/Dependencies/IPlug"
[ -f VST3_SDK/pluginterfaces/base/funknown.h ] || ./download-vst3-sdk.sh
[ -f CLAP_SDK/include/clap/clap.h ] || ./download-clap-sdks.sh
echo "iPlug2 is ready in $DIR"
