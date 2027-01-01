#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Checks that a big-endian machine reads the tables as this one does, and runs
# the physics and script tests there. Needs Docker and a desktop build in build/.
# Give the tables to check, or none for all those in tables/.
set -e
cd "$(dirname "$0")/.."
docker build -q -t vxpinball-be -f cmake/ps3/Dockerfile.bigendian cmake/ps3 >/dev/null
[ $# -gt 0 ] || set -- tables/*.vpx
out=build-be
mkdir -p $out
g++ -std=c++17 -O2 -Isrc tests/fingerprint.cpp build/libcore.a -lz -o $out/fingerprint.host
for f; do printf '%s|' "$f"; $out/fingerprint.host "$f"; done > $out/host.txt
# Tables may be links to elsewhere, so their folders go in too.
links=$(for f; do printf ' -v %s:%s:ro' "$(dirname "$(readlink -f "$f")")" "$(dirname "$(readlink -f "$f")")"; done | tr ' ' '\n' | paste -sd' ' | awk '{for (i = 1; i < NF; i += 2) if (!seen[$(i + 1)]++) printf "%s %s ", $i, $(i + 1)}')
docker run --rm --network none --user "$(id -u):$(id -g)" -v "$PWD:/src" $links -w /src vxpinball-be sh -ec '
    ulimit -c 0  # a crash here must not leave a core dump in the project
    cxx="powerpc64-linux-gnu-g++ -std=c++17 -O2 -static -Isrc -I/opt/be/include"
    core="src/table.cpp src/cfb.cpp"
    $cxx tests/fingerprint.cpp $core -L/opt/be/lib -lz -o build-be/fingerprint
    $cxx tests/test_physics.cpp $core src/physics.cpp src/shapes.cpp -L/opt/be/lib -lz -o build-be/test_physics
    for f; do printf "%s|" "$f"; qemu-ppc64 build-be/fingerprint "$f"; done > build-be/big.txt
    qemu-ppc64 build-be/test_physics > build-be/physics.txt 2>&1 || { tail -5 build-be/physics.txt; exit 1; }
    # The script engine, as the desktop build fetched and sandboxed it.
    V=build/libwinevbs/src
    cmake -S $V -B build-be/vbs -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=ppc64 \
        -DCMAKE_C_COMPILER=powerpc64-linux-gnu-gcc -DCMAKE_BUILD_TYPE=Release -DPLATFORM=linux \
        -DBUILD_SHARED=OFF -DBUILD_STATIC=ON > build-be/vbs.log 2>&1 &&
    cmake --build build-be/vbs -j "$(nproc)" >> build-be/vbs.log 2>&1 || { grep -m8 -i error build-be/vbs.log; exit 1; }
    vbs="-I$V/include -I$V/wine/include -I$V/atl/include -I$V/atlmfc/include -D__LIBWINEVBS__ -DWINE_UNICODE_NATIVE -DNOMINMAX -D__WINESRC__"
    $cxx $vbs tests/test_script.cpp src/game.cpp src/rom.cpp $core src/physics.cpp src/shapes.cpp \
        build-be/vbs/libwinevbs.a -L/opt/be/lib -lz -lm -pthread -o build-be/test_script
    qemu-ppc64 build-be/test_script > build-be/script.txt 2>&1 || { tail -15 build-be/script.txt; exit 1; }
    $cxx $vbs tests/probe.cpp src/game.cpp src/rom.cpp $core src/physics.cpp src/shapes.cpp \
        build-be/vbs/libwinevbs.a -L/opt/be/lib -lz -lm -pthread -o build-be/probe
    for f; do echo "== $f"; qemu-ppc64 build-be/probe "$f" 60 2>/dev/null || echo "FAILED $?"; done > build-be/play.big.txt
' sh "$@"
# The same play here, to set beside it. Times and memory differ by nature.
# (Built as the big-endian one is: without PinMAME.)
V=build/libwinevbs/src
g++ -std=c++17 -O2 -Isrc -I$V/include -I$V/wine/include -I$V/atl/include -I$V/atlmfc/include \
    -D__LIBWINEVBS__ -DWINE_UNICODE_NATIVE -DNOMINMAX -D__WINESRC__ tests/probe.cpp src/game.cpp src/rom.cpp \
    src/table.cpp src/cfb.cpp src/physics.cpp src/shapes.cpp build/libwinevbs/build/libwinevbs.a -lz -lm -pthread -o $out/probe.host
for f; do echo "== $f"; $out/probe.host "$f" 60 2>/dev/null || echo "FAILED $?"; done > $out/play.host.txt
plain() { sed -E 's/heap [0-9.]+ MB//; s/(load|start) [0-9.]+ s//; s/in [0-9.]+ s \(.*\), errors/errors/' "$1"; }
plain $out/play.host.txt > $out/play.host.plain; plain $out/play.big.txt > $out/play.big.plain
echo "play, here against big-endian:"; diff $out/play.host.plain $out/play.big.plain && echo "  the same"
if diff $out/host.txt $out/big.txt; then echo "all $# tables read alike, and the physics and script tests pass"; else exit 1; fi
