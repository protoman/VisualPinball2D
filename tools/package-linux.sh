#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Builds a .deb and an AppImage for x86-64 Linux, in Docker, into dist/.
#   tools/package-linux.sh 0.1.0 [manual.pdf]
set -e
cd "$(dirname "$0")/.."
[ -n "$1" ] || { echo "usage: $0 version [manual.pdf]" >&2; exit 2; }
docker build -t vxpinball-linux cmake/linux
mkdir -p build-linux dist
[ -z "$2" ] || cp "$2" build-linux/VXPinball-manual.pdf
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -e VERSION="$1" -v "$PWD:/src" -w /src vxpinball-linux \
    sh tools/linux/package.sh
