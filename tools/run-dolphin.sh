#!/usr/bin/env bash
# Runs a .dol in Dolphin (Flatpak) with the hub's development profile and
# prints the program's log lines (OSREPORT).
#
# Usage: tools/run-dolphin.sh <app.dol> [seconds]
#   LUWII_DOLPHIN_PROFILE  profile directory (default: inside the Flatpak's ~/.var/app,
#                        the only place the Dolphin Flatpak can write to)
#   LUWII_DOLPHIN_MMU      if 1, Dolphin emulates the MMU: a bad memory access
#                        raises the CPU's exception (DSI), as on a Wii, instead
#                        of a warning in the log (the crash report's test, #39)
#   LUWII_GDB_PORT         if set, Dolphin waits for gdb on this port. Also switches the
#                        CPU to the interpreter and enables debug mode: with the JIT,
#                        Dolphin ignores breakpoints. Connect with:
#                        powerpc-eabi-gdb app.elf -ex "target remote 127.0.0.1:PORT"
#
# The virtual SD card is the folder $PROFILE/sd (synced with Dolphin's sd.raw).
# The Flatpak cannot see /tmp, so the .dol is copied to $PROFILE/bin first.
set -euo pipefail
DOL=${1:?usage: run-dolphin.sh <app.dol> [seconds]}
SECS=${2:-60}
APP=org.DolphinEmu.dolphin-emu
PROFILE=${LUWII_DOLPHIN_PROFILE:-$HOME/.var/app/$APP/data/luwii-dev}
USERDIR=$PROFILE/user
if [ "${LUWII_DOLPHIN_MMU:-}" = 1 ]; then MMU=True; else MMU=False; fi
if [ -n "${LUWII_GDB_PORT:-}" ]; then CPUCORE=0; DEBUGMODE=True; else CPUCORE=1; DEBUGMODE=False; fi
mkdir -p "$USERDIR/Config" "$USERDIR/Logs" "$PROFILE/sd" "$PROFILE/bin"

cat > "$USERDIR/Config/Dolphin.ini" <<INI
[Analytics]
PermissionAsked = True
Enabled = False
[Core]
WiiSDCard = True
WiiSDCardAllowWrites = True
WiiSDCardEnableFolderSync = True
CPUCore = $CPUCORE
MMU = $MMU
[General]
WiiSDCardSyncFolder = $PROFILE/sd/
GDBPort = ${LUWII_GDB_PORT:--1}
[Interface]
ConfirmStop = False
UsePanicHandlers = False
LanguageCode = en
DebugModeEnabled = $DEBUGMODE
INI
# UsePanicHandlers off: an invalid memory access ("Invalid read from ...")
# goes to the log (type MASTER, enabled below) as a warning instead of a
# dialog that would hold Dolphin until the timeout; tests/dolphin.py reads
# those lines. LanguageCode = en keeps their text in English.
# Graphics as on the console, so a program can read back what it drew (the
# tests' screenshots): native resolution, the CPU's reads of the GPU's
# framebuffer (EFB) answered, and the TV framebuffer (XFB) written to the
# console's memory instead of kept on the PC's GPU only.
cat > "$USERDIR/Config/GFX.ini" <<INI
[Settings]
InternalResolution = 1
[Hacks]
EFBAccessEnable = True
XFBToTextureEnable = False
ImmediateXFBEnable = False
INI
cat > "$USERDIR/Config/Logger.ini" <<INI
[Options]
Verbosity = 4
WriteToFile = True
WriteToConsole = False
WriteToWindow = False
[Logs]
MASTER = True
OSREPORT = True
OSREPORT_HLE = True
IOS = True
IOS_NET = True
IOS_SD = True
BOOT = True
INI

cp "$DOL" "$PROFILE/bin/"
case "$DOL" in *.dol) [ -f "${DOL%.dol}.elf" ] && cp "${DOL%.dol}.elf" "$PROFILE/bin/" ;; esac
: > "$USERDIR/Logs/dolphin.log"

status=0
timeout -s INT "$SECS" flatpak run "$APP" -u "$USERDIR" -b -e "$PROFILE/bin/$(basename "$DOL")" \
  >/dev/null 2>&1 || status=$?
if [ "$status" = 124 ]; then
  echo "(timed out after ${SECS}s)" >&2
  # Interrupted, Dolphin may stay open behind a dialog (e.g. "failed to sync
  # the SD card") and hold the profile: close what is left of this profile.
  sleep 2
  pkill -f -- "-u $USERDIR " 2>/dev/null || true
  sleep 2
  pkill -9 -f -- "-u $USERDIR " 2>/dev/null || true
fi

echo "== program log (OSREPORT)"
grep -a 'OSREPORT' "$USERDIR/Logs/dolphin.log" | sed 's/^.*OSREPORT[^]]*\]: //' || true
echo "== Dolphin warnings and errors"
grep -a -E '^[0-9:]+ [^ ]+ [EW]\[' "$USERDIR/Logs/dolphin.log" | grep -v 'keys.bin' | cut -c1-200 || true
echo "== full log:    $USERDIR/Logs/dolphin.log"
echo "== virtual SD:  $PROFILE/sd"
exit "$([ "$status" = 124 ] && echo 0 || echo "$status")"
