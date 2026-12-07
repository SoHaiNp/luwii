#!/usr/bin/env bash
# Sends a .dol to the Homebrew Channel running on the Wii, over the network
# (wiiload, TCP port 4299). The Homebrew Channel must be open.
# Usage: WII_IP=<wii-ip> tools/send-wii.sh <app.dol> [args...]
#   WII_IP     the Wii's IP address (required)
#   LUWII_IMAGE  devkitPPC image that ships wiiload
# The Homebrew Channel makes the first word wiiload sends the program's
# argv[0], its path (from the card it is sd:/apps/<app>/boot.dol): the .dol's
# name goes first, as wiiload:<name>, so that args... reach the program as
# its arguments (without it, the first one was taken for the path).
set -euo pipefail
DOL=$(realpath "${1:?usage: send-wii.sh <app.dol> [args...]}")
shift
WII_IP=${WII_IP:?set WII_IP to the Wii IP address}
IMAGE=${LUWII_IMAGE:-devkitpro/devkitppc:latest}
exec docker run --rm --network host -v "$(dirname "$DOL")":/dol:ro -e WIILOAD="tcp:$WII_IP" \
  "$IMAGE" /opt/devkitpro/tools/bin/wiiload "/dol/$(basename "$DOL")" "wiiload:$(basename "$DOL")" "$@"
