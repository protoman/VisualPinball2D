# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Cross-compiles for 64-bit Windows with llvm-mingw, as tools/build-windows.sh
# does. MINGW_ROOT is the toolchain and MINGW_PREFIX holds SDL2 and zlib, both
# taken from the environment so that the builds of other people's parts see them.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(bin "$ENV{MINGW_ROOT}/bin/x86_64-w64-mingw32")
set(CMAKE_C_COMPILER "${bin}-gcc")
set(CMAKE_CXX_COMPILER "${bin}-g++")
set(CMAKE_RC_COMPILER "${bin}-windres")
set(CMAKE_AR "${bin}-ar")
set(CMAKE_RANLIB "${bin}-ranlib")
set(CMAKE_FIND_ROOT_PATH "$ENV{MINGW_ROOT}/x86_64-w64-mingw32" "$ENV{MINGW_PREFIX}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(ENV{PKG_CONFIG_LIBDIR} "$ENV{MINGW_PREFIX}/lib/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")
