#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Builds for the PlayStation 3 into build-ps3/. Needs Docker, ps3dev (PS3DEV)
# and a desktop build in build/, for the sources of the script engine and of
# PinMAME (without which the build has none).
set -e
cd "$(dirname "$0")/.."
PS3DEV=${PS3DEV:-/mnt/ExtraData/Devel/SDK/PS3/ps3dev}
docker build -q -t vxpinball-ps3 cmake/ps3 >/dev/null
docker run --rm --network none --user "$(id -u):$(id -g)" -e HOME=/tmp -e PS3DEV="$PS3DEV" \
    -e PSL1GHT="$PS3DEV" -e TARGETS="$TARGETS" -v "$PS3DEV:$PS3DEV:ro" -v "$PWD:/src" -w /src vxpinball-ps3 sh -ec '
    export PATH=$PS3DEV/bin:$PS3DEV/ppu/bin:$PATH
    cmake -S build/libwinevbs/src -B build-ps3/vbs -DCMAKE_TOOLCHAIN_FILE=/src/cmake/ps3/toolchain.cmake \
        -DCMAKE_BUILD_TYPE=Release -DPLATFORM=ps3 -DBUILD_SHARED=OFF -DBUILD_STATIC=ON
    cmake --build build-ps3/vbs -j "$(nproc)" -- -k
    # PinMAME, from the source the desktop build fetched, made to suit the console.
    if [ -d build/pinmame/src ]; then
        cmake -DFROM=/src/build/pinmame/src -DTO=/src/build-ps3/pinmame-src -P cmake/ps3/pinmame/prepare.cmake
        cmake -S build-ps3/pinmame-src -B build-ps3/pinmame -DCMAKE_TOOLCHAIN_FILE=/src/cmake/ps3/toolchain.cmake \
            -DCMAKE_BUILD_TYPE=Release -DPLATFORM=ps3 -DARCH=ppu -DBUILD_SHARED=OFF -DBUILD_STATIC=ON \
            -DPINMAME_P2K=OFF -DPINMAME_SPIKE1=OFF
        cmake --build build-ps3/pinmame -j "$(nproc)" --target pinmame_static -- -k
    fi
    cmake -S cmake/ps3 -B build-ps3/cmake -DCMAKE_TOOLCHAIN_FILE=/src/cmake/ps3/toolchain.cmake -DCMAKE_BUILD_TYPE=Release
    cmake --build build-ps3/cmake -j "$(nproc)" --target ${TARGETS:-probe rendertest vxpinball} -- -k
    for p in ${TARGETS:-probe rendertest vxpinball}; do
        mkdir -p build-ps3/$p
        ppu-strip build-ps3/cmake/$p -o build-ps3/$p/stripped
        sprxlinker build-ps3/$p/stripped
        fself build-ps3/$p/stripped build-ps3/$p/EBOOT.BIN
    done
    # The game as a package to install. Tables and helper scripts are not in it:
    # the player copies them into its folders.
    if [ -x build-ps3/vxpinball/stripped ]; then
        id=UP0001-VXPB00001_00-0000000000000000
        rm -rf build-ps3/pkg
        mkdir -p build-ps3/pkg/USRDIR/tables build-ps3/pkg/USRDIR/scripts
        cp cmake/ps3/ICON0.PNG build-ps3/pkg/
        cp cmake/ps3/README.txt build-ps3/pkg/USRDIR/tables/README.txt
        cp LICENSE LICENSE.exception build-ps3/pkg/USRDIR/
        [ ! -f build-ps3/pinmame/libpinmame.a ] ||
            cp build/pinmame/src/LICENSE build-ps3/pkg/USRDIR/LICENSE.pinmame
        mkdir -p build-ps3/pkg/USRDIR/roms
        make_self_npdrm build-ps3/vxpinball/stripped build-ps3/pkg/USRDIR/EBOOT.BIN $id >/dev/null
        sfo --title VXPinball --appid VXPB00001 -f $PS3DEV/bin/sfo.xml build-ps3/pkg/PARAM.SFO
        pkg --contentid $id build-ps3/pkg/ build-ps3/vxpinball.pkg >/dev/null
        cp build-ps3/vxpinball.pkg build-ps3/vxpinball.gnpdrm.pkg
        package_finalize build-ps3/vxpinball.gnpdrm.pkg
    fi
' > build-ps3/build.log 2>&1 || { grep -E "error|undefined reference" build-ps3/build.log | head -${LINES_SHOWN:-25}; exit 1; }
ls -l build-ps3/*/EBOOT.BIN
