#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Runs a PS3 program in RPCS3 on a screen never shown, with its settings and data
# kept under build-ps3/rpcs3home. The emulator is held to a hard limit of memory
# and processor: unlimited, it has taken all of this machine's and frozen it.
#   tools/rpcs3-test.sh EBOOT [seconds] [file that ends the run when written]
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
R=$here/build-ps3/rpcs3home
: "${RPCS3:?set RPCS3 to the emulator program}"
rm -f "$R/cache/rpcs3/TTY.log"
# The screen is KDE's window manager drawing to nothing, with the real graphics
# card: software drawing needs far more memory and processor. The limit is the
# kernel's, for all of it; no swap.
# KEYS may name a script to run beside the emulator, on the same screen, to press
# keys with xdotool, say.
if [ -n "$KEYS" ]; then
    printf '"%s" --no-gui "%s" &\nsh "%s"\nwait\n' "$RPCS3" "$1" "$KEYS" > "$R/run.sh"
else
    printf 'exec "%s" --no-gui "%s"\n' "$RPCS3" "$1" > "$R/run.sh"
fi
env -u WAYLAND_DISPLAY -u DISPLAY HOME="$R" XDG_CONFIG_HOME="$R/config" XDG_CACHE_HOME="$R/cache" \
    QT_QPA_PLATFORM=xcb APPIMAGE_EXTRACT_AND_RUN=1 \
    systemd-run --user --scope --quiet -p MemoryMax=6G -p MemorySwapMax=0 -p CPUQuota=600% \
    timeout -k 5 "${2:-60}" nice -n 10 dbus-run-session kwin_wayland --virtual --width 1280 --height 720 \
    --socket "wayland-vxp-$$" --xwayland --no-lockscreen --exit-with-session "sh $R/run.sh" > "$R/out.log" 2>&1 &
run=$!
i=0
while kill -0 $run 2>/dev/null && [ $i -lt "${2:-60}" ]; do
    sleep 1; i=$((i + 1))
    [ -s "${3:-/none}" ] && { sleep 2; break; }
    grep -qs '^DONE' "$R/cache/rpcs3/TTY.log" && break
done
# timeout passes this on to the whole of its group.
pkill -TERM -P $run 2>/dev/null || true
kill -TERM $run 2>/dev/null || true
sleep 2
kill -KILL $run 2>/dev/null || true
echo "--- after ${i}s"
cat "$R/cache/rpcs3/TTY.log" 2>/dev/null || true
