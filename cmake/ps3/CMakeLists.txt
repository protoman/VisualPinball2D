# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# The PS3 build, so far only the probe: a table read and played with no picture.
# The script engine is taken as the desktop build fetched and sandboxed it.
cmake_minimum_required(VERSION 3.16)
project(vxpinball_ps3 C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_EXTENSIONS ON)  # newlib hides much without them
set(TOP ${CMAKE_CURRENT_SOURCE_DIR}/../..)

add_executable(probe ${TOP}/tests/probe.cpp ${TOP}/src/game.cpp ${TOP}/src/rom.cpp ${TOP}/src/table.cpp
               ${TOP}/src/cfb.cpp ${TOP}/src/physics.cpp ${TOP}/src/shapes.cpp
               compat/ps3compat.c)
set(V ${TOP}/build/libwinevbs/src)
target_include_directories(probe PRIVATE ${TOP}/src ${V}/include ${V}/wine/include ${V}/atl/include ${V}/atlmfc/include)
target_compile_definitions(probe PRIVATE __LIBWINEVBS__ WINE_UNICODE_NATIVE NOMINMAX __WINESRC__)
target_link_libraries(probe ${CMAKE_BINARY_DIR}/../vbs/libwinevbs.a z rt lv2 m)
