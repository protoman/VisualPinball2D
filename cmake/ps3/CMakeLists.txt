# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# The PS3 build: the game, a probe that plays a table with no picture, and a test
# of the drawing. The script engine is taken as the desktop build fetched and
# sandboxed it.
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

# WebP pictures, which the console's SDL_image cannot read.
foreach(tool CWEBP DWEBP GIF2WEBP IMG2WEBP VWEBP WEBPINFO WEBPMUX LIBWEBPMUX ANIM_UTILS EXTRAS)
  set(WEBP_BUILD_${tool} OFF CACHE BOOL "" FORCE)
endforeach()
set(WEBP_ENABLE_SIMD OFF CACHE BOOL "" FORCE)
set(WEBP_USE_THREAD OFF CACHE BOOL "" FORCE)
add_subdirectory(/opt/libwebp ${CMAKE_BINARY_DIR}/webp EXCLUDE_FROM_ALL)

# PinMAME, for tables of machines with a ROM, if build-ps3.sh made it.
set(PINMAME ${CMAKE_BINARY_DIR}/../pinmame/libpinmame.a)

# The game itself. Its drawing calls are turned into ours by ps3/render.h.
set(APP ${TOP}/src/main.cpp ${TOP}/src/view.cpp ${TOP}/src/moment.cpp ${TOP}/src/scene.cpp ${TOP}/src/audio.cpp
        ${TOP}/src/backglass.cpp ${TOP}/src/dmd.cpp)
set_source_files_properties(${APP} PROPERTIES COMPILE_OPTIONS "-include;${TOP}/src/ps3/render.h")
add_executable(vxpinball ${APP} ${TOP}/src/ps3/render.cpp ${TOP}/src/ps3/image.cpp ${TOP}/src/game.cpp ${TOP}/src/rom.cpp ${TOP}/src/table.cpp
               ${TOP}/src/cfb.cpp ${TOP}/src/physics.cpp ${TOP}/src/shapes.cpp compat/ps3compat.c
               ${CMAKE_CURRENT_BINARY_DIR}/draw_vpo.h ${CMAKE_CURRENT_BINARY_DIR}/plain_fpo.h
               ${CMAKE_CURRENT_BINARY_DIR}/textured_fpo.h)
target_include_directories(vxpinball PRIVATE ${TOP}/src ${CMAKE_CURRENT_BINARY_DIR} $ENV{PS3DEV}/portlibs/ppu/include/SDL2
                           /opt/libwebp/src ${V}/include ${V}/wine/include ${V}/atl/include ${V}/atlmfc/include)
target_compile_definitions(vxpinball PRIVATE __LIBWINEVBS__ WINE_UNICODE_NATIVE NOMINMAX __WINESRC__)
target_link_libraries(vxpinball ${CMAKE_BINARY_DIR}/../vbs/libwinevbs.a SDL2_image SDL2_mixer SDL2 webpdecoder png jpeg z
                      vorbisfile vorbis ogg mpg123 FLAC rsx gcm_sys io audio sysutil sysmodule rt lv2 m)
if(EXISTS ${PINMAME})
  target_sources(vxpinball PRIVATE pinmame/posix.c)
  target_compile_definitions(vxpinball PRIVATE VXPINBALL_PINMAME)
  target_include_directories(vxpinball PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/pinmame
                             ${CMAKE_BINARY_DIR}/../pinmame-src/src/libpinmame)
  target_link_libraries(vxpinball ${PINMAME} z lv2 m)
endif()
