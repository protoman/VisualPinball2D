#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Builds for the PlayStation 3 into build-ps3/. Needs Docker, ps3dev (PS3DEV)
# and a desktop build in build/, for the script engine's sources.
set -e
cd "$(dirname "$0")/.."
PS3DEV=${PS3DEV:-/mnt/ExtraData/Devel/SDK/PS3/ps3dev}
docker build -q -t vxpinball-ps3 cmake/ps3 >/dev/null
docker run --rm --network none --user "$(id -u):$(id -g)" -e HOME=/tmp -e PS3DEV="$PS3DEV" \
    -e PSL1GHT="$PS3DEV" -v "$PS3DEV:$PS3DEV:ro" -v "$PWD:/src" -w /src vxpinball-ps3 sh -ec '
    export PATH=$PS3DEV/bin:$PS3DEV/ppu/bin:$PATH
    cmake -S build/libwinevbs/src -B build-ps3/vbs -DCMAKE_TOOLCHAIN_FILE=/src/cmake/ps3/toolchain.cmake \
        -DCMAKE_BUILD_TYPE=Release -DPLATFORM=ps3 -DBUILD_SHARED=OFF -DBUILD_STATIC=ON
    cmake --build build-ps3/vbs -j "$(nproc)" -- -k
    cmake -S cmake/ps3 -B build-ps3/cmake -DCMAKE_TOOLCHAIN_FILE=/src/cmake/ps3/toolchain.cmake -DCMAKE_BUILD_TYPE=Release
    cmake --build build-ps3/cmake -j "$(nproc)" --target probe rendertest -- -k
    for p in probe rendertest; do
        mkdir -p build-ps3/$p
        ppu-strip build-ps3/cmake/$p -o build-ps3/$p/stripped
        sprxlinker build-ps3/$p/stripped
        fself build-ps3/$p/stripped build-ps3/$p/EBOOT.BIN
    done
' > build-ps3/build.log 2>&1 || { grep -E "error|undefined reference" build-ps3/build.log | head -${LINES_SHOWN:-25}; exit 1; }
ls -l build-ps3/*/EBOOT.BIN
