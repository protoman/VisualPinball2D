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

# Draws a test scene with our renderer: see tools/compare-render.py.
set(S ${TOP}/src/ps3/shaders)
set(CGC $ENV{PS3DEV}/bin/rsx-cgc)
function(shader name profile source)
  add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${name}.h
    COMMAND ${CGC} -bin -profile ${profile} -o ${name} ${source}
    COMMAND ${CMAKE_COMMAND} -DBINARY=${name} -DNAME=${name} -P ${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake
    DEPENDS ${source} ${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake VERBATIM)
endfunction()
shader(draw_vpo rsx_vp ${S}/draw.vcg)
shader(plain_fpo rsx_fp ${S}/plain.fcg)
shader(textured_fpo rsx_fp ${S}/textured.fcg)
add_executable(rendertest ${TOP}/tests/rendertest.cpp ${TOP}/src/ps3/render.cpp ${CMAKE_CURRENT_BINARY_DIR}/draw_vpo.h
               ${CMAKE_CURRENT_BINARY_DIR}/plain_fpo.h ${CMAKE_CURRENT_BINARY_DIR}/textured_fpo.h)
target_include_directories(rendertest PRIVATE ${TOP}/src ${CMAKE_CURRENT_BINARY_DIR} $ENV{PS3DEV}/portlibs/ppu/include/SDL2)
target_compile_options(rendertest PRIVATE -Wall -Wextra)
target_link_libraries(rendertest SDL2 rsx gcm_sys io audio sysutil sysmodule rt lv2 m)
