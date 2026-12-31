# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Debian 12: what is built here runs on it, on Ubuntu 24.04 and on later systems.
FROM debian:bookworm
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    bison ca-certificates cmake curl file g++ gcc git make patchelf pkg-config \
    libsdl2-dev libsdl2-image-dev libsdl2-mixer-dev zlib1g-dev
