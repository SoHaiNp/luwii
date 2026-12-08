#!/usr/bin/env bash
# Builds a libretro core as a static library, out of tree.
#
# Usage: tools/build-core.sh <core> <platform>
#   core      directory name under cores/ (e.g. gambatte)
#   platform  wii   -> built in the devkitPPC Docker image (or directly when
#                      DEVKITPPC is set, e.g. inside the CI container)
#             linux -> built with the host compiler
#             linux-san -> the same, with AddressSanitizer and
#                      UndefinedBehaviorSanitizer (for make SANITIZE=1)
#   LUWII_IMAGE   devkitPPC image (default: devkitpro/devkitppc:latest)
#   LUWII_CFLAGS  extra C/C++ flags for the linux and linux-san builds
#   LUWII_SAN_FLAGS  sanitizer flags for linux-san (set by make SANITIZE=1)
#
# A change of flags since the last build of <core> <platform> starts it over
# from a fresh copy (the core's own Makefile does not track flags).
#
# cores/<core>.mk names the core's libretro Makefile (CORE_MAKEFILE) and
# its TARGET_NAME (CORE_TARGET); the Makefile must follow the libretro
# convention: platform=wii|unix, STATIC_LINKING, TARGET, and its copy of
# libretro-common in LIBRETRO_COMM_DIR (docs/cores.md).
# The core's own Makefile builds in its source tree, so the submodule is
# copied to build/cores/<core>/<platform>/ and built there; the submodule
# stays clean. Files under cores/overrides/<core>/ are then copied over the
# copy: our replacements for core files we must not ship (for Gambatte, its
# GPL-3.0 cc_resampler.c; THIRD_PARTY.md).
#
# Works without git too (from the source archive that ships with the Wii
# program): the whole folder is copied, and the core's version is read
# from SOURCE.txt at the top of the archive.
#
# Output, in build/lib/<platform>/:
#   lib<core>_libretro.a         the core
#   lib<core>_libretro_common.a  the core's own libretro-common (file, path
#                                and string helpers). Static cores leave it
#                                out because RetroArch provides its own copy;
#                                we build the core's copy with the core's
#                                flags, so each core gets the version it
#                                was written against.
# Every name the two define is prefixed with the core's (retro_run becomes
# <core>_retro_run, #115), so several cores share one program: see below.
set -euo pipefail
# When called from make, MAKEFLAGS would carry the caller's variables (e.g.
# CFLAGS=...) into the core's make and override its own "+=" assignments.
unset MAKEFLAGS MFLAGS MAKELEVEL
REPO=$(cd "$(dirname "$0")/.." && pwd)
CORE=${1:?usage: build-core.sh <core> <platform>}
PLATFORM=${2:?usage: build-core.sh <core> <platform>}
SRC=$REPO/cores/$CORE
WORK=$REPO/build/cores/$CORE/$PLATFORM
OUT=$REPO/build/lib/$PLATFORM
IMAGE=${LUWII_IMAGE:-devkitpro/devkitppc:latest}

CONF=$REPO/cores/$CORE.mk
[ -f "$CONF" ] || {
	echo "no $CONF: every core needs one (see docs/cores.md)" >&2
	exit 1
}
# "NAME := value" (one word) from the core's .mk, which make includes.
conf() {
	sed -n "s/^$1[[:space:]]*:\{0,1\}=[[:space:]]*\([^[:space:]]*\)[[:space:]]*\$/\1/p" "$CONF"
}
CORE_MAKEFILE=$(conf CORE_MAKEFILE)
CORE_TARGET=$(conf CORE_TARGET)
[ -n "$CORE_MAKEFILE" ] && [ -n "$CORE_TARGET" ] || {
	echo "$CONF needs CORE_MAKEFILE and CORE_TARGET" >&2
	exit 1
}
[ -f "$SRC/$CORE_MAKEFILE" ] || {
	echo "no $SRC/$CORE_MAKEFILE (run: git submodule update --init)" >&2
	exit 1
}

# Flags of this build (linux and linux-san only; the Wii build takes none).
case "$PLATFORM" in
linux) EXTRA="${LUWII_CFLAGS:-}" ;;
linux-san)
	[ -n "${LUWII_SAN_FLAGS:-}" ] || {
		echo "linux-san is built by: make SANITIZE=1 (it sets LUWII_SAN_FLAGS)" >&2
		exit 1
	}
	EXTRA="$LUWII_SAN_FLAGS ${LUWII_CFLAGS:-}"
	;;
*) EXTRA="" ;;
esac
# (A copy without the record is from before it existed: flags unknown.)
if [ -d "$WORK" ] && { [ ! -f "$WORK/.luwii-flags" ] ||
	[ "$(cat "$WORK/.luwii-flags")" != "$EXTRA" ]; }; then
	echo "flags changed since the last build (or unknown): rebuilding $CORE ($PLATFORM) from scratch"
	rm -rf "$WORK"
fi

mkdir -p "$WORK" "$OUT"
printf '%s' "$EXTRA" > "$WORK/.luwii-flags"
# Copy the sources (no .git); keep timestamps so rebuilds are incremental.
# The submodule's own .git (a file in a submodule), not an outer repository's.
if [ -e "$SRC/.git" ]; then
	(cd "$SRC" && git ls-files -z) | rsync -a --from0 --files-from=- "$SRC/" "$WORK/"
	VERSION=$(git -C "$SRC" rev-parse --short HEAD)
else
	rsync -a --exclude=.git "$SRC/" "$WORK/"
	VERSION=$(awk -v p="cores/$CORE" '$2 == p { sub(/^[-+ ]/, "", $1); print substr($1, 1, 7) }' \
		"$REPO/SOURCE.txt" 2>/dev/null || true)
	VERSION=${VERSION:-unknown}
fi
# Copied only where they differ, with a fresh time, so the core's make
# rebuilds what uses them even after a branch switch restored older times.
if [ -d "$REPO/cores/overrides/$CORE" ]; then
	(cd "$REPO/cores/overrides/$CORE" && find . -type f) | while read -r f; do
		cmp -s "$REPO/cores/overrides/$CORE/$f" "$WORK/$f" || {
			mkdir -p "$(dirname "$WORK/$f")"
			cp "$REPO/cores/overrides/$CORE/$f" "$WORK/$f"
		}
	done
fi

# Second pass over the core's Makefile, with STATIC_LINKING=0 so that its
# object list includes libretro-common: build only those objects (with the
# core's flags) and archive them. Never links the shared library.
COMMON_LIB=libretro_common_luwii.a
# --eval text is read before the Makefile, hence the second expansion ($$).
COMMON_RULE='.SECONDEXPANSION:
luwii-common: $$(filter $$(LIBRETRO_COMM_DIR)/%,$$(OBJECTS)) ; rm -f '$COMMON_LIB' && $(AR) rcs '$COMMON_LIB' $^'

case "$PLATFORM" in
wii)
	MAKE_WII=(make -f "$CORE_MAKEFILE" platform=wii GIT_VERSION="\" $VERSION\"" -j"$(nproc)")
	if [ -n "${DEVKITPPC:-}" ]; then
		# Already inside a devkitPPC environment (e.g. the CI container).
		run_wii() { (cd "$WORK" && "$@"); }
	else
		run_wii() {
			docker run --rm -v "$REPO":/work -w "/work/build/cores/$CORE/$PLATFORM" \
				-u "$(id -u):$(id -g)" "$IMAGE" "$@"
		}
	fi
	run_wii "${MAKE_WII[@]}"
	run_wii "${MAKE_WII[@]}" STATIC_LINKING=0 --eval="$COMMON_RULE" luwii-common
	LIB=$WORK/${CORE_TARGET}_libretro_wii.a
	;;
linux | linux-san)
	# Extra flags go through the environment: on the make command line they
	# would override the Makefile's own "+=" assignments.
	MAKE_LINUX=(make -C "$WORK" -f "$CORE_MAKEFILE" platform=unix
		GIT_VERSION="\" $VERSION\"" -j"$(nproc)")
	export CFLAGS="$EXTRA" CXXFLAGS="$EXTRA"
	"${MAKE_LINUX[@]}" STATIC_LINKING=1 TARGET="${CORE_TARGET}_libretro_linux.a"
	"${MAKE_LINUX[@]}" STATIC_LINKING=0 --eval="$COMMON_RULE" luwii-common
	LIB=$WORK/${CORE_TARGET}_libretro_linux.a
	;;
*)
	echo "unknown platform: $PLATFORM (wii, linux, linux-san)" >&2
	exit 1
	;;
esac

[ -n "$(ar t "$WORK/$COMMON_LIB")" ] || {
	echo "no libretro-common objects found for $CORE (LIBRETRO_COMM_DIR?)" >&2
	exit 1
}

# Every name the two libraries define for the rest of the program gets the
# core's prefix (#115): retro_run becomes <core>_retro_run, and so do the
# core's own globals and its libretro-common's. Several cores then live in
# one program, each calling only its own functions (two cores share
# hundreds of names: the libretro API, libretro-common, option tables;
# FCEUmm's md5_finish met rcheevos', #101). The member objects keep their
# names, so the link map still traces each one to its source file
# (tools/check-licenses.py). Undefined names (the C library, libstdc++) are
# not touched.
case "$PLATFORM" in
wii)
	# shellcheck disable=SC2016 # expanded in the image
	BIN='"$DEVKITPPC"/bin/powerpc-eabi-'
	tool() { run_wii sh -c "$BIN$1 \"\$@\"" "$1" "${@:2}"; }
	LIB_NAME=$(basename "$LIB")
	;;
*)
	tool() { (cd "$WORK" && "$@"); }
	LIB_NAME=$(basename "$LIB")
	;;
esac
SYMS=.luwii-prefix.syms
# nm -P: "name type value size" per symbol, "lib.a[member.o]:" per member.
tool nm -g --defined-only -P "$LIB_NAME" "$COMMON_LIB" |
	awk -v p="${CORE}_" 'NF >= 2 && $2 ~ /^[A-Za-z]$/ && !seen[$1]++ { print $1, p $1 }' \
		> "$WORK/$SYMS"
grep -q "^retro_run ${CORE}_retro_run\$" "$WORK/$SYMS" || {
	echo "$CORE: retro_run not found among the libraries' symbols" >&2
	exit 1
}
tool objcopy --redefine-syms="$SYMS" "$LIB_NAME" luwii-prefixed-core.a
tool objcopy --redefine-syms="$SYMS" "$COMMON_LIB" luwii-prefixed-common.a
# Checked, not assumed: no name of the core's left unprefixed.
left=$(tool nm -g --defined-only -P luwii-prefixed-core.a luwii-prefixed-common.a |
	awk -v p="${CORE}_" 'NF >= 2 && $2 ~ /^[A-Za-z]$/ && index($1, p) != 1 { print $1 }' |
	head -5)
[ -z "$left" ] || {
	echo "$CORE: names left without the prefix: $left" >&2
	exit 1
}
cp "$WORK/luwii-prefixed-core.a" "$OUT/lib${CORE}_libretro.a"
cp "$WORK/luwii-prefixed-common.a" "$OUT/lib${CORE}_libretro_common.a"
echo "built $OUT/lib${CORE}_libretro.a and lib${CORE}_libretro_common.a ($CORE $VERSION, $PLATFORM;" \
	"$(wc -l < "$WORK/$SYMS") names prefixed ${CORE}_)"
