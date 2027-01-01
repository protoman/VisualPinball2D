# What the PS3 cross toolchain (ps3dev, mounted from the host) needs to run,
# and to build the script engine: see tools/build-ps3.sh.
FROM ubuntu:26.04
RUN apt-get update && apt-get install -y --no-install-recommends cmake make bison ca-certificates \
    libgmp10 libmpfr6 libmpc3 curl libisl23 libzstd1 libssl3t64 zlib1g libncurses6 libexpat1 libelf1t64
# The PS3's SDL_image cannot read WebP, which many tables use (BSD licence).
RUN set -e; mkdir -p /opt/libwebp; curl -fsSL https://github.com/webmproject/libwebp/archive/refs/tags/v1.5.0.tar.gz \
    | tar xz -C /opt/libwebp --strip-components=1
