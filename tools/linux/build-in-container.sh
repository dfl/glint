#!/bin/bash
# Runs inside the glint-linux container (see run.sh).
set -euo pipefail
case "$(uname -m)" in aarch64|arm64) arch=arm64 ;; *) arch=x64 ;; esac
libs=/work/tree/third_party/skia/linux/$arch/Release

cd /work/tree/third_party/skia/src/skia
python3 bin/fetch-gn >/dev/null   # replaces the checkout's gn, in the overlay only
cd /work/tree
if [ ! -f "$libs/libskia.a" ]; then
  node third_party/glint/scripts/init_skia.mjs --source --skip-sync --target linux \
    --arch $arch --backend cpu --config Release
fi
ls "$libs"

cmake -S third_party/glint/bench -B build-tests -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DGLINT_DEPS_DIR=/work/tree/third_party/skia -DGLINT_WITH_JS=ON -DGLINT_ENABLE_INSPECTOR=OFF
tests="glint_html_test glint_css_test glint_js_test glint_ax_test glint_page_test glint_view_linux_test"
cmake --build build-tests --target $tests

failed=0
for t in $tests; do
  out=$(xvfb-run -a build-tests/$t 2>&1) || failed=1
  echo "$out" | grep -E "^FAIL" || true
  echo "== $t: $(echo "$out" | tail -1)"
done
exit $failed
