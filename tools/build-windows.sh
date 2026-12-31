#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Cross-builds for 64-bit Windows into build-win/, and with a version number
# packs dist/VXPinball-<version>-windows-x64.zip.
#   tools/build-windows.sh [version [manual.pdf]]
# Needs llvm-mingw (MINGW_ROOT) and the MinGW builds of SDL2, SDL2_image and
# SDL2_mixer in one folder (SDL_PREFIX). By default both are looked for in
# $WINDOWS_SDK, laid out as rockbot's build-windows.sh leaves them.
set -e
cd "$(dirname "$0")/.."
top=$PWD
sdk=${WINDOWS_SDK:-/mnt/ExtraData/Devel/SDK/Windows}
export MINGW_ROOT="${MINGW_ROOT:-$(ls -d "$sdk"/llvm-mingw-*-ucrt-*/ | tail -1)}"
sdl=${SDL_PREFIX:-$sdk/deps/mingw-x86_64-sdl2/prefix}
[ -x "$MINGW_ROOT/bin/x86_64-w64-mingw32-g++" ] || { echo "no llvm-mingw: set MINGW_ROOT" >&2; exit 1; }
[ -f "$sdl/bin/SDL2.dll" ] || { echo "no SDL2 for MinGW: set SDL_PREFIX" >&2; exit 1; }

# The SDL libraries and zlib, together in a folder of this build's own.
export MINGW_PREFIX=$top/build-win/deps
mkdir -p "$MINGW_PREFIX"
cp -a "$sdl/." "$MINGW_PREFIX/"
sed -i "s|^prefix=.*|prefix=$MINGW_PREFIX|" "$MINGW_PREFIX"/lib/pkgconfig/*.pc
toolchain=$top/cmake/windows/toolchain-mingw.cmake
if [ ! -f "$MINGW_PREFIX/lib/libzlibstatic.a" ]; then
    zlib=build-win/zlib-1.3.1
    curl -fsSL -o build-win/zlib.tar.gz https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz
    echo "9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23  build-win/zlib.tar.gz" | sha256sum -c -
    tar xzf build-win/zlib.tar.gz -C build-win
    cmake -S $zlib -B $zlib/build -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$MINGW_PREFIX"
    cmake --build $zlib/build -j "$(nproc)" --target zlibstatic
    cp $zlib/zlib.h $zlib/build/zconf.h "$MINGW_PREFIX/include/"
    cp $zlib/build/libzlibstatic.a "$MINGW_PREFIX/lib/"
fi

cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DCMAKE_BUILD_TYPE=Release \
    -DZLIB_LIBRARY="$MINGW_PREFIX/lib/libzlibstatic.a" -DZLIB_INCLUDE_DIR="$MINGW_PREFIX/include"
cmake --build build-win -j "$(nproc)" --target vxpinball
[ -n "$1" ] || exit 0

name=VXPinball-$1-windows-x64
out=build-win/$name
rm -rf "$out"
mkdir -p "$out/tables" "$out/roms" "$out/scripts" "$out/backglass" "$out/licenses" dist
cp build-win/vxpinball.exe build-win/pinmame/build/pinmame64.dll build-win/libwinevbs/build/winevbs64.dll "$out/"
cp "$MINGW_PREFIX"/bin/SDL2.dll "$MINGW_PREFIX"/bin/SDL2_image.dll "$MINGW_PREFIX"/bin/SDL2_mixer.dll "$out/"
# SDL_image loads these when a table has WebP pictures, as many do.
webp=build-win/SDL2_image-runtime.zip
[ -f $webp ] || curl -fsSL -o $webp https://github.com/libsdl-org/SDL_image/releases/download/release-2.8.12/SDL2_image-2.8.12-win32-x64.zip
unzip -o -j -q $webp 'optional/libwebp-7.dll' 'optional/libwebpdemux-2.dll' 'optional/LICENSE.webp.txt' -d "$out"
mv "$out/LICENSE.webp.txt" "$out/licenses/libwebp.txt"
cp "$MINGW_ROOT"/x86_64-w64-mingw32/bin/libc++.dll "$MINGW_ROOT"/x86_64-w64-mingw32/bin/libunwind.dll "$out/"
"$MINGW_ROOT"/bin/x86_64-w64-mingw32-strip "$out"/vxpinball.exe "$out"/pinmame64.dll "$out"/winevbs64.dll
cp tools/windows/get-scripts.bat tools/windows/get-scripts.ps1 "$out/"
cp tools/windows/README.txt "$out/README.txt"
cp LICENSE LICENSE.exception "$out/licenses/"
cp build-win/pinmame/src/LICENSE "$out/licenses/PinMAME.txt"
cp /usr/share/common-licenses/LGPL-2.1 "$out/licenses/LGPL-2.1.txt"
cp "$MINGW_ROOT"/LICENSE.TXT "$out/licenses/llvm-mingw.txt"
cp tools/linux/THIRD-PARTY.md "$out/licenses/THIRD-PARTY.md"
sed -i '/^The AppImage also/,$d' "$out/licenses/THIRD-PARTY.md"
echo 'SDL2, SDL2_image, SDL2_mixer (zlib licence), zlib, libwebp (BSD), and the libc++ and libunwind of llvm-mingw are included.
No tables, ROMs or Visual Pinball scripts are included.' >> "$out/licenses/THIRD-PARTY.md"
[ -z "$2" ] || cp "$2" "$out/VXPinball-manual.pdf"
rm -f "dist/$name.zip"
(cd build-win && zip -qr "../dist/$name.zip" "$name")
ls -l "dist/$name.zip"
