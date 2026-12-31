# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Debian 12: what is built here runs on it, on Ubuntu 24.04 and on later systems.
FROM debian:bookworm
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    bison ca-certificates cmake curl file g++ gcc git make patchelf pkg-config \
    libsdl2-dev libsdl2-image-dev libsdl2-mixer-dev zlib1g-dev
# The AppImage carries its own SDL_image and SDL_mixer, with only the formats
# tables use. Debian's bring in MIDI and TIFF, and with them GPL libraries, which
# must not be shipped together with PinMAME.
RUN apt-get install -y --no-install-recommends libwebp-dev libjpeg-dev libpng-dev
RUN set -e; cd /tmp; \
    curl -fsSL https://github.com/libsdl-org/SDL_image/releases/download/release-2.6.3/SDL2_image-2.6.3.tar.gz | tar xz; \
    curl -fsSL https://github.com/libsdl-org/SDL_mixer/releases/download/release-2.6.3/SDL2_mixer-2.6.3.tar.gz | tar xz; \
    cmake -S SDL2_image-2.6.3 -B image -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/opt/sdl \
        -DCMAKE_INSTALL_LIBDIR=lib -DSDL2IMAGE_SAMPLES=OFF -DSDL2IMAGE_DEPS_SHARED=OFF -DSDL2IMAGE_TIF=OFF \
        -DSDL2IMAGE_AVIF=OFF -DSDL2IMAGE_JXL=OFF -DSDL2IMAGE_WEBP=ON; \
    cmake --build image -j "$(nproc)" --target install; \
    cmake -S SDL2_mixer-2.6.3 -B mixer -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/opt/sdl \
        -DCMAKE_INSTALL_LIBDIR=lib -DSDL2MIXER_SAMPLES=OFF -DSDL2MIXER_MIDI=OFF -DSDL2MIXER_MOD=OFF \
        -DSDL2MIXER_OPUS=OFF -DSDL2MIXER_FLAC=OFF -DSDL2MIXER_WAVPACK=OFF -DSDL2MIXER_GME=OFF \
        -DSDL2MIXER_MP3_DRMP3=ON -DSDL2MIXER_MP3_MPG123=OFF -DSDL2MIXER_VORBIS=STB; \
    cmake --build mixer -j "$(nproc)" --target install; mkdir -p /opt/sdl/licenses; cp SDL2_image-2.6.3/LICENSE.txt /opt/sdl/licenses/SDL_image.txt; \
    cp SDL2_mixer-2.6.3/LICENSE.txt /opt/sdl/licenses/SDL_mixer.txt; rm -rf /tmp/SDL2_* /tmp/image /tmp/mixer
