// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The console maps no files: PinMAME is told that it failed, as it may be.
#pragma once
#include <sys/types.h>
#define PROT_READ 1
#define MAP_PRIVATE 2
#define MAP_FAILED ((void*)-1)
static inline void* mmap(void* at, size_t length, int protect, int flags, int fd, off_t offset) {
    (void)at, (void)length, (void)protect, (void)flags, (void)fd, (void)offset;
    return MAP_FAILED;
}
static inline int munmap(void* at, size_t length) {
    (void)at, (void)length;
    return -1;
}
