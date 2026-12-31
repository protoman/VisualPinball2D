# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Debian bookworm: its C library and SDL are older than Recalbox 10's, so what
# is built here runs there.
FROM debian:bookworm
RUN dpkg --add-architecture armhf && apt-get update && apt-get install -y --no-install-recommends \
    bison ca-certificates cmake crossbuild-essential-armhf file git make pkg-config \
    libsdl2-dev:armhf libsdl2-image-dev:armhf libsdl2-mixer-dev:armhf zlib1g-dev:armhf
