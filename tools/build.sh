#!/usr/bin/env bash
# Builds a devkitPPC project inside Docker.
# Usage: tools/build.sh <project-dir> [make-targets...]
#   LUWII_IMAGE  devkitPPC image (default: devkitpro/devkitppc:latest)
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
DIR=$(cd "${1:?usage: build.sh <project-dir> [make-targets...]}" && pwd)
shift
IMAGE=${LUWII_IMAGE:-devkitpro/devkitppc:latest}
case "$DIR" in "$REPO"*) ;; *) echo "the directory must be inside $REPO" >&2; exit 1;; esac
exec docker run --rm -v "$REPO":/work -w "/work${DIR#$REPO}" -u "$(id -u):$(id -g)" \
  "$IMAGE" make -j"$(nproc)" "$@"
