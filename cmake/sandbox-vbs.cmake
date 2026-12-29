# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Tables are downloaded from anywhere, so their scripts must not reach the file
# system or a shell. Removes those two objects from the script engine.
set(file "${SOURCE}/wine/dlls/vbscript/global.c")
file(READ "${file}" text)
foreach(progid "Scripting.FileSystemObject" "WScript.Shell")
  set(open "if (!vbs_wcsicmp(progid, L\"${progid}\")) {")
  set(shut "if (0 && !vbs_wcsicmp(progid, L\"${progid}\")) {")
  string(FIND "${text}" "${shut}" done)
  if(done EQUAL -1)
    string(FIND "${text}" "${open}" found)
    if(found EQUAL -1)
      message(FATAL_ERROR "sandbox: cannot find ${progid} in ${file}")
    endif()
    string(REPLACE "${open}" "${shut}" text "${text}")
  endif()
endforeach()
file(WRITE "${file}" "${text}")
