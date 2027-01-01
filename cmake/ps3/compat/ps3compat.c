/* SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception */
/* Functions the script engine and the C++ library call that the PS3 lacks. */
#include <ctype.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/systime.h>
#include <sys/thread.h>
#include <time.h>

int sched_yield(void) {
    sysThreadYield();
    return 0;
}

int clock_gettime(clockid_t clock, struct timespec *t) {
    u64 seconds = 0, nanoseconds = 0;
    (void)clock; /* the one clock there is */
    sysGetCurrentTime(&seconds, &nanoseconds);
    t->tv_sec = seconds;
    t->tv_nsec = nanoseconds;
    return 0;
}

/* There are no links to read. */
ssize_t readlink(const char *path, char *buffer, size_t size) {
    (void)path;
    (void)buffer;
    (void)size;
    errno = EINVAL;
    return -1;
}

/* Names against patterns with * and ?, which is all that is asked. */
int fnmatch(const char *pattern, const char *name, int flags) {
    const int fold = flags != 0;
    for (; *pattern; ++pattern, ++name) {
        if (*pattern == '*') {
            do
                if (!fnmatch(pattern + 1, name, flags)) return 0;
            while (*name++);
            return 1;
        }
        if (!*name) return 1;
        if (*pattern != '?' && *pattern != *name &&
            !(fold && tolower((unsigned char)*pattern) == tolower((unsigned char)*name)))
            return 1;
    }
    return *name != 0;
}

/* Asked by std::filesystem for how long a path may be. */
long pathconf(const char *path, int name) {
    (void)path;
    (void)name;
    return 1024;
}
