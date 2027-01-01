# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Makes a copy of PinMAME's source that builds for the PlayStation 3:
#   cmake -DFROM=<PinMAME source> -DTO=<copy> -P prepare.cmake
file(REMOVE_RECURSE ${TO})
file(COPY ${FROM}/ DESTINATION ${TO})

# The console is big-endian.
file(READ ${TO}/cmake/libpinmame/CMakeLists.txt build)
string(REGEX REPLACE "\n[ \t]*LSB_FIRST[ \t]*\n" "\n" build "${build}")
string(REGEX REPLACE "cmake_minimum_required[^\n]*"
  "cmake_minimum_required(VERSION 3.13)\ninclude_directories(BEFORE ${CMAKE_CURRENT_LIST_DIR})" build "${build}")
file(WRITE ${TO}/CMakeLists.txt "${build}")

# Threads of the console's own, in the one C++ file and the header it takes.
foreach(name src/libpinmame/libpinmame.cpp src/libpinmame/plugins/ControllerPlugin.h)
  file(READ ${TO}/${name} code)
  string(REPLACE "std::this_thread::get_id()" "ps3pm::this_thread_id()" code "${code}")
  string(REPLACE "std::thread" "ps3pm::thread" code "${code}")
  string(REPLACE "std::shared_mutex" "ps3pm::mutex" code "${code}")
  string(REPLACE "std::mutex" "ps3pm::mutex" code "${code}")
  string(REPLACE "std::condition_variable" "ps3pm::condition_variable" code "${code}")
  file(WRITE ${TO}/${name} "#include \"threads.hpp\"\n${code}")
endforeach()
