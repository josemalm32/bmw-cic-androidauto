#!/bin/sh
# Collect the logs from the car without installing anything.
#
# The car has one USB port.  The wireless dongle goes in for the test, and the
# stick goes in afterwards to fetch what the test left behind:
#
#   1. ./tools/collect_logs.sh prepare /media/<stick>
#      (the stick is plugged into the car afterwards)
#   2. put the dongle in the car, test, take the dongle out, put the stick in
#   3. ./tools/collect_logs.sh show /media/<stick>
#
# The installer on the stick sees the marker file and copies the logs to
# AALOGS/ and stops: nothing is installed, the flash is not touched and the car
# does not reboot.  The logs stay on the car as well.
#
# The mount point is the one the stick has on this machine.  Without an argument
# the script looks for it.
set -e

MARKER=AAPLOGS

usage() {
	echo "usage: $0 prepare|show [mountpoint]"
	echo "  prepare  ask the next visit of the stick for the logs only"
	echo "  show     print the logs that were collected"
	exit 2
}

find_stick() {
	if [ -n "$1" ]; then
		echo "$1"
		return 0
	fi
	for d in /media/* /run/media/*/* /mnt/*; do
		[ -d "$d" ] || continue
		if [ -d "$d/AAP" ] || [ -d "$d/AALOGS" ] || [ -f "$d/$MARKER" ]; then
			echo "$d"
			return 0
		fi
	done
	return 1
}

case "${1:-}" in
prepare)
	STICK=$(find_stick "${2:-}") || { echo "the stick is not mounted"; usage; }
	: > "$STICK/$MARKER"
	echo "the stick asks for the logs only: $STICK/$MARKER"
	echo "now: the dongle in the car, test, dongle out, stick in"
	;;
show)
	STICK=$(find_stick "${2:-}") || { echo "the stick is not mounted"; usage; }
	[ -d "$STICK/AALOGS" ] || { echo "no logs on the stick: $STICK/AALOGS"; exit 1; }
	echo "== the report of the installer =="
	cat "$STICK/AAINSTALL.TXT" 2>/dev/null || echo "(none)"
	for f in "$STICK"/AALOGS/*/*; do
		[ -f "$f" ] || continue
		echo
		echo "== $f =="
		cat "$f"
	done
	;;
*)
	usage
	;;
esac
