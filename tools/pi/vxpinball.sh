#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Starts VXPinball on Recalbox. The program is on /overlay, where files can be
# executed; tables and the rest are on the share partition.
cd /recalbox/share/vxpinball || exit 1
export XDG_DATA_HOME=/recalbox/share/saves
export LD_LIBRARY_PATH=/overlay/vxpinball
# Recalbox mixes sound in PulseAudio: go through it and never to the sound card.
# Opening the card directly takes it from the server, and a stuck audio driver
# can leave a process that cannot be killed. With no server there is no sound.
export SDL_AUDIODRIVER=pulseaudio
export PULSE_SERVER=unix:/run/user/0/pulse/native
# Short of memory, the system is to stop this program and nothing else.
echo 1000 > /proc/self/oom_score_adj 2>/dev/null
# Swap, only while playing, for tables larger than the memory holds: a file on
# the card. (Compressed swap in memory failed to write when memory ran short.)
swapfile=/overlay/vxpinball/swapfile
[ -f "$swapfile" ] && ! grep -q "$swapfile" /proc/swaps && swapon "$swapfile"
off() {
    grep -q "$swapfile" /proc/swaps && swapoff "$swapfile"
}
trap off EXIT
trap 'exit 1' HUP INT TERM

# Status 3: the program left to save memory. Start again, at the table list.
while :; do
    /overlay/vxpinball/vxpinball --fullscreen tables 2>"$XDG_DATA_HOME/vxpinball-errors.txt"
    status=$?
    [ $status -eq 3 ] || exit $status
done
