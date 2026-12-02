#!/usr/bin/env bash
# Copies the devkitPPC toolchain, libogc and the portlibs out of the Docker
# image into a local folder, so editors (VS Code IntelliSense) can find the
# Wii headers and query the real cross compiler. Builds still run in Docker.
#
# Usage: tools/setup-ide.sh [--force]
#   LUWII_IMAGE       devkitPPC image (default: devkitpro/devkitppc:latest)
#   LUWII_DEVKITPRO   destination (default: ~/.local/share/luwii/devkitpro)
#
# The destination is outside the repository (about 460 MB). It records the
# image ID it came from; run again after pulling a new image (or --force).
# An existing destination is only replaced if it was created by this script.
set -euo pipefail
IMAGE=${LUWII_IMAGE:-devkitpro/devkitppc:latest}
DEST=$(realpath -m "${LUWII_DEVKITPRO:-$HOME/.local/share/luwii/devkitpro}")
PARENT=$(dirname "$DEST")
STAMP=$DEST/.image-id
PARTS=(devkitPPC libogc portlibs/wii portlibs/ppc)

# Refuse to replace a directory this script did not create (e.g. a typo
# pointing at $HOME): it must be missing, empty, or carry our stamp file.
if [ -e "$DEST" ] && [ ! -f "$STAMP" ] && [ -n "$(ls -A "$DEST" 2>/dev/null)" ]; then
	echo "refusing to replace $DEST: it exists and was not created by setup-ide.sh" >&2
	exit 1
fi

IMAGE_ID=$(docker image inspect --format '{{.Id}}' "$IMAGE" 2>/dev/null) || {
	echo "image $IMAGE not found; run: docker pull $IMAGE" >&2
	exit 1
}
if [ "${1:-}" != "--force" ] && [ -f "$STAMP" ] && [ "$(cat "$STAMP")" = "$IMAGE_ID" ]; then
	echo "up to date: $DEST ($IMAGE)"
	exit 0
fi

mkdir -p "$PARENT"
TMP=$(mktemp -d "$PARENT/.devkitpro-new.XXXXXX")
OLD=""
CID=""
cleanup() {
	[ -n "$CID" ] && docker rm -f "$CID" >/dev/null 2>&1
	rm -rf "$TMP"
	[ -n "$OLD" ] && rm -rf "$OLD"
	return 0
}
trap cleanup EXIT

CID=$(docker create "$IMAGE")
for part in "${PARTS[@]}"; do
	mkdir -p "$TMP/$(dirname "$part")"
	docker cp "$CID:/opt/devkitpro/$part" "$TMP/$part"
done
echo "$IMAGE_ID" > "$TMP/.image-id"

# Swap: move the old copy aside first, so a failure never leaves us without
# one; the old copy is deleted by the trap.
if [ -e "$DEST" ]; then
	OLD=$(mktemp -d "$PARENT/.devkitpro-old.XXXXXX")
	mv "$DEST" "$OLD/"
fi
mv "$TMP" "$DEST"
echo "installed $DEST from $IMAGE"
"$DEST/devkitPPC/bin/powerpc-eabi-gcc" --version | head -1
