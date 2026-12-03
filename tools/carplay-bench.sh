#!/bin/sh
# Bench launcher. Run with Android Auto idle and the AAPlugin page open.
set -eu
# MFi: with no argument the receiver uses /mnt/hbdebug/aap/carplay/mfi.p7b + mfi.pk8
# (installed from MFI.P7B / MFI.PK8 on the stick). Extra arguments go to cic_carplay.
base=/mnt/hbdebug/aap
fifo=/tmp/aap.carplay.input
lock=/tmp/aap.carplay.lock
mkdir "$lock" || exit 1
receiver=
cleanup() {
    if [ -n "$receiver" ]; then
        kill "$receiver" 2>/dev/null || :
        wait "$receiver" 2>/dev/null || :
    fi
    rm -f "$fifo"
    rmdir "$lock"
}
trap cleanup 0
trap 'exit 130' INT
trap 'exit 143' TERM
rm -f "$fifo"
umask 077
mkfifo "$fifo"
"$base/cic_carplay" "$@" &
receiver=$!
wait "$receiver"
