#!/bin/bash
# One-time setup for cross-compiling glint for Windows x64 on macOS.
# Downloads Microsoft's Windows SDK and CRT with xwin, which means accepting
# Microsoft's licence for them. Needs Homebrew llvm (clang-cl) and lld (lld-link),
# and cargo to install xwin if it isn't on PATH.
#
#   tools/win-cross/setup.sh [WORK]     (default ./glint-win-cross)
#
# Leaves WORK/splat (SDK and CRT, ~630 MB), WORK/xwin-cache (~1 GB, safe to delete)
# and WORK/fake: the folder layout Skia's GN expects for clang_win, win_vc and win_sdk.
set -euo pipefail
work="${1:-$PWD/glint-win-cross}"
mkdir -p "$work" && work="$(cd "$work" && pwd)"
llvm="$(brew --prefix llvm)"
lld_link="$(command -v lld-link || echo "$llvm/bin/lld-link")"
[ -x "$llvm/bin/clang-cl" ] || { echo "clang-cl missing: brew install llvm"; exit 1; }
[ -x "$lld_link" ] || { echo "lld-link missing: brew install lld"; exit 1; }

xwin="$(command -v xwin || true)"
if [ -z "$xwin" ]; then
  cargo install xwin --locked --root "$work/tools"
  xwin="$work/tools/bin/xwin"
fi
[ -d "$work/splat/sdk" ] || "$xwin" --accept-license --cache-dir "$work/xwin-cache" splat --output "$work/splat"

s="$work/splat"
sdk_ver="$(ls "$s/sdk/include" | grep -m1 '^10\.')"
clang_ver="$(ls "$llvm/lib/clang" | sort -n | tail -1)"
rm -rf "$work/fake"
f="$work/fake"
mkdir -p "$f/clang/bin" "$f/clang/lib/clang" "$f/vc/Tools/MSVC/14.99.99999/lib" \
         "$f/sdk/Include/$sdk_ver.0" "$f/sdk/Lib/$sdk_ver.0/ucrt" "$f/sdk/Lib/$sdk_ver.0/um"
ln -s "$llvm/bin/clang-cl" "$f/clang/bin/clang-cl"
ln -s "$lld_link" "$f/clang/bin/lld-link"
ln -s "$llvm/lib/clang/$clang_ver" "$f/clang/lib/clang/$clang_ver"
ln -s "$s/crt/include" "$f/vc/Tools/MSVC/14.99.99999/include"
ln -s "$s/crt/lib/x86_64" "$f/vc/Tools/MSVC/14.99.99999/lib/x64"
for d in ucrt shared um winrt; do ln -s "$s/sdk/include/$d" "$f/sdk/Include/$sdk_ver.0/$d"; done
ln -s "$s/sdk/lib/ucrt/x86_64" "$f/sdk/Lib/$sdk_ver.0/ucrt/x64"
ln -s "$s/sdk/lib/um/x86_64" "$f/sdk/Lib/$sdk_ver.0/um/x64"
echo "Windows SDK $sdk_ver and CRT ready in $work"

# Arial in the Wine prefix build.sh runs the tests in, as Windows has it: without
# it Wine draws pages that ask for Arial in another font. Copied from macOS; the
# font isn't in the repo.
arial=/System/Library/Fonts/Supplemental/Arial.ttf
if command -v wine >/dev/null && [ -f "$arial" ]; then
  export WINEPREFIX="$work/wineprefix" WINEDEBUG=-all
  [ -d "$WINEPREFIX/drive_c/windows/Fonts" ] || { wineboot -i >/dev/null 2>&1; wineserver -w; }
  cp "$arial" "$WINEPREFIX/drive_c/windows/Fonts/arial.ttf"
  wine reg add 'HKLM\Software\Microsoft\Windows NT\CurrentVersion\Fonts' /v 'Arial (TrueType)' /d arial.ttf /f >/dev/null 2>&1
  wineserver -w
  echo "Arial installed in $WINEPREFIX"
else
  echo "no Wine or no $arial: the tests will run without Arial"
fi
