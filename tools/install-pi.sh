#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Puts what tools/build-pi.sh built on a Recalbox, with an entry in its menu
# (under Ports). Give the Pi's address, then any tables to copy along:
#   tools/install-pi.sh recalbox.local tables/example.vpx
# Table helper scripts, ROMs and backglasses found here go too. More tables can
# be dropped into the share folder vxpinball/tables at any time.
# PI_SSH replaces the ssh command, such as one that knows the password.
set -e
cd "$(dirname "$0")/.."
[ -n "$1" ] || { echo "usage: $0 address [table.vpx ...]" >&2; exit 2; }
run=${PI_SSH:-ssh root@$1}
shift
[ -f build-pi/vxpinball ] || { echo "run tools/build-pi.sh first" >&2; exit 1; }

share=/recalbox/share
home=$share/vxpinball
$run "mkdir -p /overlay/vxpinball $home/tables $home/scripts $home/roms $home/backglass \
    $share/roms/ports/VXPinball $share/system/.emulationstation"

# $1: a file here, $2: where it goes there
put() {
    echo "  $1"
    $run "cat > '$2.new' && mv '$2.new' '$2'" < "$1"
}

put build-pi/vxpinball /overlay/vxpinball/vxpinball
# The library is asked for by its full version number.
for lib in build-pi/pinmame/build/libpinmame.so.*; do put "$lib" "/overlay/vxpinball/$(basename "$lib")"; done
$run "chmod 755 /overlay/vxpinball/vxpinball"
# For tables larger than the memory holds; the launcher switches it on.
$run "f=/overlay/vxpinball/swapfile; [ -f \$f ] && [ \$(wc -c < \$f) -eq 671088640 ] || { rm -f \$f; dd if=/dev/zero of=\$f bs=1M count=640 2>/dev/null && chmod 600 \$f && mkswap \$f >/dev/null; }"
for f in vxpinball.sh hook.sh patch.py; do put tools/pi/$f $home/$f; done
for f in scripts/* roms/*.zip; do [ ! -f "$f" ] || put "$f" "$home/$f"; done

for table in "$@"; do
    name=$(basename "$table" .vpx)
    put "$table" "$home/tables/$name.vpx"
    for glass in "backglass/$name.directb2s" "$(dirname "$table")/$name.directb2s"; do
        [ ! -f "$glass" ] || put "$glass" "$home/backglass/$name.directb2s"
    done
done

$run "echo VXPinball > $share/roms/ports/VXPinball/VXPinball.vxp"
# A system list of the user's own is added to, not replaced.
list=$share/system/.emulationstation/systemlist.xml
if $run "[ -f $list ] && ! grep -q 'name=\"vxpinball\"' $list"; then
    echo "$list exists: add the entry in tools/pi/systemlist.xml to it by hand" >&2
else
    put tools/pi/systemlist.xml $list
fi
hook="sh $home/hook.sh \"\$1\"  # VXPinball"
$run "grep -qs '# VXPinball' $share/system/custom.sh || echo '$hook' >> $share/system/custom.sh
sh $home/hook.sh start; sync"
echo "Installed. Restart EmulationStation (or the Pi) to see VXPinball under Ports."
