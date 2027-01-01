# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
cmake_minimum_required(VERSION 3.16)
project(vxpinball C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# pkg-config works both on a desktop and with a Buildroot cross toolchain.
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL REQUIRED IMPORTED_TARGET sdl2 SDL2_image SDL2_mixer)
find_package(ZLIB REQUIRED)

# A cross build's toolchain applies to what is built from elsewhere too.
set(TOOLCHAIN_ARG "")
if(CMAKE_TOOLCHAIN_FILE)
  set(TOOLCHAIN_ARG -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE})
endif()

# VBScript engine for table scripts (from Wine, LGPL). Needs bison to build.
include(ExternalProject)
set(VBS_SOURCE ${CMAKE_BINARY_DIR}/libwinevbs/src)
set(VBS_BINARY ${CMAKE_BINARY_DIR}/libwinevbs/build)
# The names those parts give themselves and what they make, for Windows.
set(EXT_PLATFORM linux)
set(VBS_KIND STATIC)
set(VBS_SHARED OFF)
set(VBS_STATIC ON)
set(VBS_LIBRARY ${VBS_BINARY}/libwinevbs.a)
set(VBS_IMPORT "")
set(VBS_LIBRARIES "")
set(VBS_EXPORTS "")
if(WIN32)
  # There it is made to be a DLL: linked in, its own HeapAlloc and the like
  # clash with the system's.
  set(EXT_PLATFORM win-mingw)
  set(VBS_KIND SHARED)
  set(VBS_SHARED ON)
  set(VBS_STATIC OFF)
  set(VBS_LIBRARY ${VBS_BINARY}/winevbs64.dll)
  set(VBS_IMPORT ${VBS_BINARY}/libwinevbs64.dll.a)
  # Without its list, only a few functions are exported, and the program would
  # silently use Windows' own script engine and arrays instead.
  set(VBS_EXPORTS ${VBS_SOURCE}/winevbs64.def)
  # llvm-mingw keeps the clock it uses in its thread library.
  set(VBS_LIBRARIES "-Wl,-Bstatic -lwinpthread -Wl,-Bdynamic -lkernel32 -luser32 -ladvapi32 -lshell32 -lole32 -loleaut32 -luuid")
endif()

ExternalProject_Add(libwinevbs_build
  GIT_REPOSITORY https://github.com/vpinball/libwinevbs
  GIT_TAG 47d6341ecb9e6e78ee0a8bdfa22b253a111a4345
  SOURCE_DIR ${VBS_SOURCE}
  BINARY_DIR ${VBS_BINARY}
  CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DPLATFORM=${EXT_PLATFORM} -DARCH=x64
             -DBUILD_SHARED=${VBS_SHARED} -DBUILD_STATIC=${VBS_STATIC}
             "-DCMAKE_C_STANDARD_LIBRARIES=${VBS_LIBRARIES}"
             "-DCMAKE_SHARED_LINKER_FLAGS=${VBS_EXPORTS}"
             -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER} ${TOOLCHAIN_ARG}
  PATCH_COMMAND ${CMAKE_COMMAND} -DSOURCE=${VBS_SOURCE} -P ${CMAKE_SOURCE_DIR}/cmake/sandbox-vbs.cmake
  COMMAND ${CMAKE_COMMAND} -DSOURCE=${VBS_SOURCE} -P ${CMAKE_SOURCE_DIR}/cmake/trim-vbs.cmake
  BUILD_BYPRODUCTS ${VBS_LIBRARY} ${VBS_IMPORT}
  INSTALL_COMMAND "")
add_library(winevbs ${VBS_KIND} IMPORTED)
set_target_properties(winevbs PROPERTIES IMPORTED_LOCATION ${VBS_LIBRARY})
if(WIN32)
  set_target_properties(winevbs PROPERTIES IMPORTED_IMPLIB ${VBS_IMPORT})
endif()
add_dependencies(winevbs libwinevbs_build)

# PinMAME runs the ROM of machines that have one. It is large and takes a while
# to build; turn it off to do without.
option(VXPINBALL_PINMAME "Build with PinMAME" ON)
add_library(rom STATIC src/rom.cpp)
target_include_directories(rom PUBLIC src)
target_compile_options(rom PRIVATE -Wall -Wextra)
if(VXPINBALL_PINMAME)
  set(PINMAME_SHA 9821572f6c1ece729ca10cd6b4c981e482e5cfbb)
  set(PINMAME_SOURCE ${CMAKE_BINARY_DIR}/pinmame/src)
  set(PINMAME_BINARY ${CMAKE_BINARY_DIR}/pinmame/build)
  set(PINMAME_ARCH x64)
  set(PINMAME_FLAGS "")
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    set(PINMAME_ARCH aarch64)
  elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^arm")
    set(PINMAME_ARCH armv7)
    # Its vector code asks for ARMv8 instructions on an ARMv8 core such as the Pi 3's.
    set(PINMAME_FLAGS "-mfpu=neon-fp-armv8")
  endif()
  set(PINMAME_LIBRARY ${PINMAME_BINARY}/libpinmame.so)
  set(PINMAME_IMPORT "")
  if(WIN32)
    set(PINMAME_LIBRARY ${PINMAME_BINARY}/pinmame64.dll)
    set(PINMAME_IMPORT ${PINMAME_BINARY}/pinmame64.dll.a)
    # It has its own __builtin_ctz for old MinGW, which newer compilers refuse.
    set(PINMAME_FLAGS "-D__builtin_ctz=__builtin_ctz -I${CMAKE_SOURCE_DIR}/cmake/windows/case")
  endif()
  ExternalProject_Add(pinmame_build
    URL https://github.com/vpinball/pinmame/archive/${PINMAME_SHA}.tar.gz
    SOURCE_DIR ${PINMAME_SOURCE}
    BINARY_DIR ${PINMAME_BINARY}
    PATCH_COMMAND ${CMAKE_COMMAND} -E copy <SOURCE_DIR>/cmake/libpinmame/CMakeLists.txt <SOURCE_DIR>/CMakeLists.txt
    CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DPLATFORM=${EXT_PLATFORM} -DARCH=${PINMAME_ARCH} -DBUILD_STATIC=OFF
               -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER} -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER} ${TOOLCHAIN_ARG}
               "-DCMAKE_C_FLAGS=${CMAKE_C_FLAGS} ${PINMAME_FLAGS}"
               "-DCMAKE_CXX_FLAGS=${CMAKE_CXX_FLAGS} ${PINMAME_FLAGS}"
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --target pinmame_shared --parallel
    BUILD_BYPRODUCTS ${PINMAME_LIBRARY} ${PINMAME_IMPORT}
    INSTALL_COMMAND "")
  add_library(pinmame SHARED IMPORTED)
  set_target_properties(pinmame PROPERTIES IMPORTED_LOCATION ${PINMAME_LIBRARY})
  if(WIN32)
    set_target_properties(pinmame PROPERTIES IMPORTED_IMPLIB ${PINMAME_IMPORT})
  endif()
  add_dependencies(rom pinmame_build)
  target_include_directories(rom SYSTEM PRIVATE ${PINMAME_SOURCE}/src/libpinmame)
  target_compile_definitions(rom PRIVATE VXPINBALL_PINMAME)
  target_link_libraries(rom PRIVATE pinmame)
endif()

# Everything that does not need SDL, so it can be tested without a display.
add_library(core STATIC src/physics.cpp src/shapes.cpp src/table.cpp src/cfb.cpp)
target_include_directories(core PUBLIC src)
target_link_libraries(core PRIVATE ZLIB::ZLIB)
target_compile_options(core PRIVATE -Wall -Wextra)

add_library(game STATIC src/game.cpp)
add_dependencies(game libwinevbs_build)
target_include_directories(game SYSTEM PRIVATE
  ${VBS_SOURCE}/include ${VBS_SOURCE}/wine/include ${VBS_SOURCE}/atl/include ${VBS_SOURCE}/atlmfc/include)
target_compile_definitions(game PRIVATE __LIBWINEVBS__ WINE_UNICODE_NATIVE NOMINMAX __WINESRC__)
target_compile_options(game PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(game PUBLIC core rom PRIVATE winevbs m)

add_executable(vxpinball src/main.cpp src/view.cpp src/moment.cpp src/scene.cpp src/audio.cpp src/backglass.cpp src/dmd.cpp)
if(WIN32)
    enable_language(RC)
    target_sources(vxpinball PRIVATE cmake/windows/app.rc)
elseif(CMAKE_CROSSCOMPILING)
    # So that the crash report in the log can name the functions.
    target_compile_options(vxpinball PRIVATE -funwind-tables)
    add_compile_options(-funwind-tables)
    set_target_properties(vxpinball PROPERTIES ENABLE_EXPORTS ON)
endif()
target_link_libraries(vxpinball PRIVATE game PkgConfig::SDL)
target_compile_options(vxpinball PRIVATE -Wall -Wextra)

enable_testing()
add_executable(test_physics tests/test_physics.cpp)
target_link_libraries(test_physics PRIVATE core)
add_test(NAME physics COMMAND test_physics)
add_executable(test_script tests/test_script.cpp)
target_link_libraries(test_script PRIVATE game)
add_test(NAME script COMMAND test_script)
# Smaller copies of large pictures, for machines short of memory.
add_executable(shrink-pictures EXCLUDE_FROM_ALL tools/shrink-pictures.cpp)
target_link_libraries(shrink-pictures PRIVATE core PkgConfig::SDL)
# Plays a table with no picture, for trying a new machine; not a test.
add_executable(probe tests/probe.cpp)
target_link_libraries(probe PRIVATE game)
add_executable(test_controls tests/test_controls.cpp)
target_include_directories(test_controls PRIVATE src)
target_link_libraries(test_controls PRIVATE PkgConfig::SDL)
add_test(NAME controls COMMAND test_controls)
