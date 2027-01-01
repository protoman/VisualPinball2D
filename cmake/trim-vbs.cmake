# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Every Scripting.Dictionary reserves a hash table of 509 slots, 8 KB, and a
# table's script may make tens of thousands: one takes 190 MB that way, which a
# small machine does not have. The number of slots only sets how long a search
# of a large dictionary takes.
set(file "${SOURCE}/wine/dlls/scrrun/dictionary.c")
file(READ "${file}" text)
set(open "#define BUCKET_COUNT  509\n")
set(shut "#define BUCKET_COUNT  31\n")
string(FIND "${text}" "${shut}" done)
if(done EQUAL -1)
  string(FIND "${text}" "${open}" found)
  if(found EQUAL -1)
    message(FATAL_ERROR "trim: cannot find BUCKET_COUNT in ${file}")
  endif()
  string(REPLACE "${open}" "${shut}" text "${text}")
  file(WRITE "${file}" "${text}")
endif()
