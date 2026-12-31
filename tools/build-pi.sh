#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Cross-builds for Recalbox on a Raspberry Pi 3, in Docker, into build-pi/.
# Arguments go to the build, such as: tools/build-pi.sh --target vxpinball
set -e
cd "$(dirname "$0")/.."
docker build -t vxpinball-pi cmake/pi
mkdir -p build-pi
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD:/src" -w /src vxpinball-pi sh -c '
    cmake -S . -B build-pi -DCMAKE_TOOLCHAIN_FILE=/src/cmake/pi/toolchain-armhf.cmake &&
    cmake --build build-pi -j "$(nproc)" "$@"' sh "$@"
