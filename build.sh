#!/bin/sh
# Build out/HatInTime-Android-Lazy-<version>.apk (Clean-Room Lazy JIT; no game files required!)
# or out/HatInTime-Android-<version>.apk (AOT static recompilation from your own PC copy).
#
#   ./build.sh                                 (Clean-Room Lazy JIT edition — zero game files needed)
#   ./build.sh "/path/to/A Hat in Time"        (AOT static recompilation from your own PC copy)
# Optional env: JOBS=8, FORCE=1, IMAGE=hatintime-build,
#               HAT_KEYSTORE, HAT_KEYSTORE_PASSWORD, HAT_KEY_ALIAS, HAT_KEY_PASSWORD
set -e
ROOT=$(cd "$(dirname "$0")" && pwd)
IMAGE=${IMAGE:-hatintime-build}

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  echo "== building Docker image $IMAGE (first run only)"
  docker build -t "$IMAGE" "$ROOT/docker"
fi

if [ -z "${1:-}" ] || [ "${1:-}" = "--lazy" ]; then
  exec docker run --rm \
    -v "$ROOT":/w \
    -w /w \
    -e JOBS="${JOBS:-$(nproc 2>/dev/null || echo 8)}" \
    -e W64_LAZY_JIT=1 \
    -e HAT_KEYSTORE="${HAT_KEYSTORE:-}" \
    -e HAT_KEYSTORE_PASSWORD="${HAT_KEYSTORE_PASSWORD:-}" \
    -e HAT_KEY_ALIAS="${HAT_KEY_ALIAS:-}" \
    -e HAT_KEY_PASSWORD="${HAT_KEY_PASSWORD:-}" \
    "$IMAGE" sh tools/build.sh --lazy
fi

IN=$1
if [ -d "$IN" ]; then
  MOUNT=$(cd "$IN" && pwd)
  ARG=/game
else
  MOUNT=$(cd "$(dirname "$IN")" && pwd)
  ARG="/game/$(basename "$IN")"
fi

exec docker run --rm \
  -v "$ROOT":/w \
  -v "$MOUNT":/game:ro \
  -w /w \
  -e JOBS="${JOBS:-$(nproc 2>/dev/null || echo 8)}" \
  -e FORCE="${FORCE:-}" \
  -e HAT_KEYSTORE="${HAT_KEYSTORE:-}" \
  -e HAT_KEYSTORE_PASSWORD="${HAT_KEYSTORE_PASSWORD:-}" \
  -e HAT_KEY_ALIAS="${HAT_KEY_ALIAS:-}" \
  -e HAT_KEY_PASSWORD="${HAT_KEY_PASSWORD:-}" \
  "$IMAGE" sh tools/build.sh "$ARG"
