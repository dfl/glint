#!/bin/bash
# Builds and runs glint's tests on this Mac. CI's macOS job is optional (its hosted
# arm64 runners were often not there), so run this before pushing.
#
#   tools/mac/run.sh [SKIA_DIR] [BUILD]
#
# SKIA_DIR  Skia's libraries, as init_skia.mjs puts them (default $GLINT_DEPS_DIR,
#           else third_party/skia beside this checkout's folder)
# BUILD     the build folder (default build-mac beside this checkout's folder)
#
# The checkout's folder must be called glint: the tests include "glint/...".
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
glint="$(cd "$here/../.." && pwd)"
[ "$(basename "$glint")" = glint ] || { echo "the checkout's folder must be called glint, not $(basename "$glint")" >&2; exit 1; }
skia="${1:-${GLINT_DEPS_DIR:-$glint/../third_party/skia}}"
[ -d "$skia" ] || { echo "no Skia at $skia: pass SKIA_DIR or set GLINT_DEPS_DIR" >&2; exit 1; }
skia="$(cd "$skia" && pwd)"
build="${2:-$glint/../build-mac}"

cmake -S "$glint/bench" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DGLINT_DEPS_DIR="$skia" -DGLINT_WITH_JS=ON -DGLINT_ENABLE_INSPECTOR=OFF >/dev/null
wanted="glint_html_test glint_css_test glint_js_test glint_ax_test glint_page_test glint_view_test glint_partial_test"
have=$(ninja -C "$build" -t targets all | sed -n 's/^\(glint_[a-z_]*\): .*/\1/p')
tests=""
for t in $wanted; do grep -qx "$t" <<<"$have" && tests="$tests $t"; done
cmake --build "$build" --target $tests

rc=0
for t in $tests; do
  start=$SECONDS
  if out=$("$build/$t" 2>&1); then status=ok; else status=FAIL; rc=1; fi
  echo "$out" | grep -E "^FAIL" || true
  printf '%-4s %-20s %s (%ds)\n' "$status" "$t" "$(echo "$out" | tail -1)" $((SECONDS - start))
done
exit $rc
