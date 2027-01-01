/* SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception */
/* What the script engine expects of the C library and the PS3's lacks. Put in
   front of every file by cmake/ps3/toolchain.cmake. */
#ifndef VXPINBALL_PS3COMPAT_H
#define VXPINBALL_PS3COMPAT_H
#include <locale.h>
#include <stdio.h>
#include <time.h>
#include <wchar.h>

/* There is only the "C" locale here, so choosing one does nothing. */
typedef void *locale_t;  /* a pointer, as elsewhere: it is swapped atomically as one */
#define LC_ALL_MASK 0
static inline locale_t newlocale(int mask, const char *name, locale_t base) { (void)mask; (void)name; (void)base; return (locale_t)1; }  /* 0 would mean it failed */
static inline locale_t uselocale(locale_t locale) { (void)locale; return 0; }
static inline void freelocale(locale_t locale) { (void)locale; }

/* As macros these look inside a FILE; the engine gives them a void pointer. */
#undef ferror
#undef feof

/* newlib names the monotonic clock only if told the system has one. */
#ifndef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC ((clockid_t)4)
#endif
#ifndef CLOCK_BOOTTIME
#define CLOCK_BOOTTIME CLOCK_MONOTONIC
#endif

#ifdef __cplusplus
/* Its C++ library leaves out std:: forms of some maths. Only those we use: the
   rest would ask for functions the C library does not have. */
#include <cmath>
#include <cstdlib>
namespace std {
using ::lround;
using ::_Exit;
inline float remainder(float a, float b) { return ::remainderf(a, b); }
inline double remainder(double a, double b) { return ::remainder(a, b); }
inline float hypot(float a, float b) { return ::hypotf(a, b); }
inline double hypot(double a, double b) { return ::hypot(a, b); }
}
#endif
#endif
