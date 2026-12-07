#!/usr/bin/env bash
# The benchmark bench on a real Wii (#18, docs/benchmark.md): runs each game
# with each .dol, one after the other, over the network (wiiload, through
# tools/send-wii.sh). Each run times FRAMES frames and writes its report to
# luwii/bench/ on the card, then the program goes back to the Homebrew
# Channel, which this script waits for before the next run.
#
# Usage: WII_IP=<wii-ip> tools/bench-wii.sh [options] <app.dol>... -- <game>...
#   <game>        a game on the card, as the program sees it:
#                 sd:/luwii/roms/<file>
#   -f FRAMES     frames per run (default 3600: a minute of a 60 Hz game;
#                 at most 36000)
#   -k KEYS       the button script (--bench-keys), the same for every run
#   -r REPEATS    runs of each .dol on each game (default 1)
#   -w SECONDS    the longest wait for the Homebrew Channel between runs
#                 (default 300)
# The Homebrew Channel must be open on the Wii at the start. Afterwards, put
# the card in the computer and make the table:
#   tools/bench-table.py <card>/luwii/bench
set -euo pipefail
here=$(dirname "$(realpath "$0")")
usage() { sed -n '/^# Usage/,/^#   tools\/bench-table/p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 2; }

frames=3600 keys="" repeats=1 wait_s=300
while getopts "f:k:r:w:h" opt; do
	case $opt in
	f) frames=$OPTARG ;;
	k) keys=$OPTARG ;;
	r) repeats=$OPTARG ;;
	w) wait_s=$OPTARG ;;
	*) usage ;;
	esac
done
shift $((OPTIND - 1))
dols=() games=()
while [ $# -gt 0 ] && [ "$1" != "--" ]; do dols+=("$1"); shift; done
[ $# -gt 0 ] && shift
games=("$@")
[ ${#dols[@]} -gt 0 ] && [ ${#games[@]} -gt 0 ] || usage
for n in "$frames" "$repeats" "$wait_s"; do
	case $n in '' | *[!0-9]*) echo "bench-wii: not a number: $n" >&2; exit 2 ;; esac
done
# As the program's --bench (else it shows an error and sends no report).
if [ "$frames" -lt 1 ] || [ "$frames" -gt 36000 ]; then
	echo "bench-wii: -f takes 1 to 36000 frames" >&2; exit 2
fi
if [ "$repeats" -lt 1 ] || [ "$wait_s" -lt 1 ]; then
	echo "bench-wii: -r and -w take 1 or more" >&2; exit 2
fi
for dol in "${dols[@]}"; do
	[ -f "$dol" ] || { echo "bench-wii: no such .dol: $dol" >&2; exit 2; }
done
for game in "${games[@]}"; do
	case $game in sd:/*) ;; *) echo "bench-wii: a game is a path on the card (sd:/luwii/roms/...): $game" >&2; exit 2 ;; esac
done
: "${WII_IP:?set WII_IP to the Wii IP address}"

runs=$(( ${#dols[@]} * ${#games[@]} * repeats ))
# Each run is a start of the program: luwii.log rotates, 5 kept (the
# reports are outside it).
if [ "$runs" -gt 5 ]; then
	echo "bench-wii: $runs runs: only the last 5 runs' logs stay on the card (the reports all do)"
fi
args=(--bench "$frames")
[ -n "$keys" ] && args+=(--bench-keys "$keys")

# wiiload fails while the program runs (nothing listens): tried again until
# the Homebrew Channel is back. Each try is cut at 60 s: with the Wii's
# network down, a connection may hang rather than be refused. After a send,
# a pause: the channel is still starting the program.
send() {
	local start=$SECONDS out
	until out=$(timeout 60 "$here/send-wii.sh" "$@" 2>&1); do
		if [ $((SECONDS - start)) -ge "$wait_s" ]; then
			echo "bench-wii: the Homebrew Channel did not answer for ${wait_s} s; wiiload said:" >&2
			echo "$out" >&2
			return 1
		fi
		sleep 3
	done
	sleep 10
}

i=0
for r in $(seq "$repeats"); do
	for game in "${games[@]}"; do
		for dol in "${dols[@]}"; do
			i=$((i + 1))
			echo "bench-wii: run $i of $runs: $(basename "$dol"), $game ($frames frames)"
			send "$dol" "${args[@]}" "$game"
		done
	done
done
echo "bench-wii: all sent; the last run ends when the Homebrew Channel is back. Then the"
echo "reports are in luwii/bench on the card: tools/bench-table.py <card>/luwii/bench"
