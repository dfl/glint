#!/bin/bash
# Builds Skia (CPU backend, Release, no ICU) and glint's tests for Windows x64,
# then runs the tests under Wine. Run setup.sh first.
#
#   tools/win-cross/build.sh SKIA_SRC [WORK]   (default ./glint-win-cross)
#
# SKIA_SRC is a Skia checkout with its deps synced; it isn't written to.
# glint is built from a copy in WORK/src/glint, which gets a CPU
# glint_render_backend.h without touching this checkout's.
#
# The GN args follow init_skia.mjs's, plus three for this cross build:
# --target (Homebrew clang-cl defaults to the host's arm64) and
# SKCMS_DISABLE_HSW/SKX (newer clang lacks a builtin Skia m130's skcms uses for AVX2).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
glint="$(cd "$here/../.." && pwd)"
skia_src="$(cd "${1:?usage: build.sh SKIA_SRC [WORK]}" && pwd)"
work="$(cd "${2:-$PWD/glint-win-cross}" && pwd)"
[ -d "$work/fake" ] || { echo "run tools/win-cross/setup.sh $work first"; exit 1; }
llvm="$(brew --prefix llvm)"

libs="$work/deps/win/x64/Release"
if [ ! -f "$libs/skia.lib" ]; then
  "$skia_src/bin/gn" gen "$work/skia-out" --root="$skia_src" --args="
is_debug = false
is_official_build = true
skia_use_system_libjpeg_turbo = false
skia_use_system_libpng = false
skia_use_system_libwebp = false
skia_use_system_zlib = false
skia_use_system_expat = false
skia_use_system_icu = false
skia_use_system_harfbuzz = false
skia_use_libwebp_decode = true
skia_use_libwebp_encode = false
skia_use_xps = false
skia_use_dng_sdk = false
skia_use_expat = true
skia_use_icu = false
skia_use_gl = false
skia_use_dawn = false
skia_use_direct3d = false
skia_use_metal = false
skia_enable_gpu = false
skia_enable_graphite = false
skia_enable_svg = true
skia_enable_skottie = false
skia_enable_pdf = false
skia_enable_skparagraph = false
skia_enable_tools = false
target_cpu = \"x64\"
target_os = \"win\"
is_trivial_abi = false
extra_cflags = [ \"/MT\", \"-D__RTMINTRIN_H\", \"--target=x86_64-pc-windows-msvc\", \"-DSKCMS_DISABLE_HSW\", \"-DSKCMS_DISABLE_SKX\" ]
clang_win = \"$work/fake/clang\"
win_vc = \"$work/fake/vc\"
win_sdk = \"$work/fake/sdk\""
  ninja -C "$work/skia-out" skia svg skshaper
  mkdir -p "$libs" "$work/deps/src"
  cp "$work/skia-out"/*.lib "$libs/"
  printf '{\n  "compiler": "clang-cl",\n  "config": "Release",\n  "backend": "cpu",\n  "crossCompiled": "macOS"\n}\n' > "$libs/glint_skia_build.json"
  ln -sfn "$skia_src" "$work/deps/src/skia"
fi
for l in "$libs"/*.lib; do
  n=$("$llvm/bin/llvm-nm" -u "$l" 2>/dev/null | grep -E '(^| )(_?u_|_?ubidi_|_?ubrk_|.*SkUnicode|_?hb_)' | grep -vc Bicubic || true)
  echo "$(basename "$l"): $n undefined ICU/SkUnicode/HarfBuzz symbols"
done

mkdir -p "$work/src/glint"
rsync -a --delete --exclude .git --exclude 'build*' --exclude glint_render_backend.h "$glint/" "$work/src/glint/"
cat > "$work/src/glint/glint_render_backend.h" <<'H'
#pragma once
#define GLINT_RENDER_BACKEND_CPU    0
#define GLINT_RENDER_BACKEND_OPENGL 1
#define GLINT_RENDER_BACKEND_D3D12  2
#define GLINT_RENDER_BACKEND_DAWN   3
#define GLINT_RENDER_BACKEND_METAL  4
#define GLINT_RENDER_BACKEND GLINT_RENDER_BACKEND_CPU
#define GLINT_RENDER_GPU 0
H
cmake -S "$work/src/glint/bench" -B "$work/glint-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$here/toolchain-win.cmake" -DGLINT_WIN_SPLAT="$work/splat" \
  -DGLINT_DEPS_DIR="$work/deps" -DGLINT_ENABLE_INSPECTOR=OFF
tests="glint_html_test glint_css_test glint_ax_test glint_bench"
ninja -C "$work/glint-build" $tests glint_shot

export WINEPREFIX="$work/wineprefix" WINEDEBUG=-all
failed=0
for t in glint_html_test glint_css_test glint_ax_test; do
  out=$(wine "$work/glint-build/$t.exe" 2>/dev/null) || failed=1
  echo "$out" | grep -E "^FAIL" || true
  echo "== $t: $(echo "$out" | tr -d '\r' | tail -1)"
done
out=$(wine "$work/glint-build/glint_bench.exe" --verify --frames 3 2>/dev/null) || failed=1
echo "== glint_bench --verify: $(echo "$out" | tr -d '\r' | tail -1)"
echo "glint_shot: wine $work/glint-build/glint_shot.exe PAGE.html OUT.png 1100 720 2"
exit $failed
