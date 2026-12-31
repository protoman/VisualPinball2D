#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Run at boot by Recalbox's custom.sh: teaches its launcher to start VXPinball,
# on a copy in memory, so that no file of the system is changed. If the launcher
# is not as expected, after an upgrade, it is left alone.
[ "$1" = stop ] && exit 0
here=$(dirname "$0")
src=$(python3 -c 'import configgen, os; print(os.path.dirname(configgen.__file__))') || exit 1
grep -q " $src " /proc/mounts && exit 0  # done already
copy=/tmp/vxpinball-configgen
rm -rf "$copy"
cp -a "$src" "$copy" && python3 "$here/patch.py" "$copy" && mount --bind "$copy" "$src"
