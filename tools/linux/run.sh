#!/bin/bash
# Builds Skia (from init_skia.mjs --source) and glint's tests for Linux in a
# container, then runs the tests under Xvfb. Needs podman: the Skia checkout is
# mounted as an overlay (:O), so the Linux gn and build files never touch it.
#
#   tools/linux/run.sh SKIA_SRC [WORK]
#
# SKIA_SRC  a Skia checkout with its deps synced (e.g. third_party/skia/src/skia)
# WORK      where Skia's libraries and the test build go (default ./glint-linux)
#
# The architecture is the host's (arm64 on Apple silicon). A second run reuses
# the Skia libraries in WORK; delete WORK/tree/third_party/skia/linux to rebuild.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
glint="$(cd "$here/../.." && pwd)"
skia_src="$(cd "${1:?usage: run.sh SKIA_SRC [WORK]}" && pwd)"
work="${2:-$PWD/glint-linux}"
mkdir -p "$work/tree/third_party/skia/src"
work="$(cd "$work" && pwd)"

podman build -q -t glint-linux -f "$here/Containerfile" "$here" >/dev/null
podman run --rm \
  -v "$work/tree:/work/tree" \
  -v "$glint:/work/tree/third_party/glint:O" \
  -v "$skia_src:/work/tree/third_party/skia/src/skia:O" \
  -v "$here/build-in-container.sh:/work/build.sh:ro" \
  glint-linux /work/build.sh
