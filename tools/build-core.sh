#!/usr/bin/env bash
# Builds a libretro core as a static library, out of tree.
#
# Usage: tools/build-core.sh <core> <platform>
#   core      directory name under cores/ (e.g. gambatte)
#   platform  wii   -> built in the devkitPPC Docker image (or directly when
#                      DEVKITPPC is set, e.g. inside the CI container)
#             linux -> built with the host compiler
#   LUWII_IMAGE   devkitPPC image (default: devkitpro/devkitppc:latest)
#   LUWII_CFLAGS  extra C/C++ flags for the linux build (e.g. sanitizers)
#
# Assumes the core's Makefile.libretro uses TARGET_NAME == <core>.
# The core's own Makefile builds in its source tree, so the submodule is
# copied to build/cores/<core>/<platform>/ and built there; the submodule
# stays clean. Output: build/lib/<platform>/lib<core>_libretro.a
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
CORE=${1:?usage: build-core.sh <core> <platform>}
PLATFORM=${2:?usage: build-core.sh <core> <platform>}
SRC=$REPO/cores/$CORE
WORK=$REPO/build/cores/$CORE/$PLATFORM
OUT=$REPO/build/lib/$PLATFORM
IMAGE=${LUWII_IMAGE:-devkitpro/devkitppc:latest}

[ -f "$SRC/Makefile.libretro" ] || {
	echo "no $SRC/Makefile.libretro (run: git submodule update --init)" >&2
	exit 1
}

mkdir -p "$WORK" "$OUT"
# Copy the sources (no .git); keep timestamps so rebuilds are incremental.
(cd "$SRC" && git ls-files -z) | rsync -a --from0 --files-from=- "$SRC/" "$WORK/"
VERSION=$(git -C "$SRC" rev-parse --short HEAD)

case "$PLATFORM" in
wii)
	MAKE_WII=(make -f Makefile.libretro platform=wii GIT_VERSION="\" $VERSION\"" -j"$(nproc)")
	if [ -n "${DEVKITPPC:-}" ]; then
		# Already inside a devkitPPC environment (e.g. the CI container).
		(cd "$WORK" && "${MAKE_WII[@]}")
	else
		docker run --rm -v "$REPO":/work -w "/work/build/cores/$CORE/$PLATFORM" \
			-u "$(id -u):$(id -g)" "$IMAGE" "${MAKE_WII[@]}"
	fi
	LIB=$WORK/${CORE}_libretro_wii.a
	;;
linux)
	# Extra flags go through the environment: on the make command line they
	# would override the Makefile's own "+=" assignments.
	CFLAGS="${LUWII_CFLAGS:-}" CXXFLAGS="${LUWII_CFLAGS:-}" \
		make -C "$WORK" -f Makefile.libretro platform=unix STATIC_LINKING=1 \
		TARGET="${CORE}_libretro_linux.a" GIT_VERSION="\" $VERSION\"" -j"$(nproc)"
	LIB=$WORK/${CORE}_libretro_linux.a
	;;
*)
	echo "unknown platform: $PLATFORM (wii, linux)" >&2
	exit 1
	;;
esac

cp "$LIB" "$OUT/lib${CORE}_libretro.a"
echo "built $OUT/lib${CORE}_libretro.a ($CORE $VERSION, $PLATFORM)"
