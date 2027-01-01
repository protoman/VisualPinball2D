// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The POSIX threads and semaphores that PinMAME's C code takes, which this
// toolchain declares and does not have, over the console's own. Only what it
// calls, as it calls it: no attributes, no recursive mutexes.
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ppu-lv2.h>  // which sys/cond.h takes for granted
#include <sys/cond.h>
#include <sys/mutex.h>
#include <sys/sem.h>
#include <sys/systime.h>
#include <sys/thread.h>
#include <unistd.h>

struct pthread_mutex_t_ {
    sys_mutex_t id;
};
struct pthread_cond_t_ {
    sys_cond_t id;
    int made;  // it is bound to a mutex, so made when first waited on
};
struct sem_t_ {
    sys_sem_t id;
};

int pthread_mutex_init(pthread_mutex_t* mutex, const pthread_mutexattr_t* unused) {
    (void)unused;
    struct pthread_mutex_t_* m = malloc(sizeof *m);
    if (!m) return ENOMEM;
    sys_mutex_attr_t attr;
    memset(&attr, 0, sizeof attr);
    attr.attr_protocol = SYS_MUTEX_PROTOCOL_PRIO;
    attr.attr_recursive = SYS_MUTEX_ATTR_NOT_RECURSIVE;
    attr.attr_pshared = SYS_MUTEX_ATTR_NOT_PSHARED;
    attr.attr_adaptive = SYS_MUTEX_ATTR_NOT_ADAPTIVE;
    if (sysMutexCreate(&m->id, &attr)) {
        free(m);
        return EAGAIN;
    }
    *mutex = m;
    return 0;
}

// One set to PTHREAD_MUTEX_INITIALIZER is made when first used.
static struct pthread_mutex_t_* made(pthread_mutex_t* mutex) {
    if (*mutex == PTHREAD_MUTEX_INITIALIZER) {
        pthread_mutex_t fresh;
        if (pthread_mutex_init(&fresh, NULL) == 0 &&
            !__sync_bool_compare_and_swap(mutex, PTHREAD_MUTEX_INITIALIZER, fresh))
            pthread_mutex_destroy(&fresh);  // another thread was first
    }
    return *mutex;
}

int pthread_mutex_destroy(pthread_mutex_t* mutex) {
    if (*mutex && *mutex != PTHREAD_MUTEX_INITIALIZER) {
        sysMutexDestroy((*mutex)->id);
        free(*mutex);
    }
    *mutex = NULL;
    return 0;
}

int pthread_mutex_lock(pthread_mutex_t* mutex) { return sysMutexLock(made(mutex)->id, 0) ? EINVAL : 0; }
int pthread_mutex_unlock(pthread_mutex_t* mutex) { return sysMutexUnlock(made(mutex)->id) ? EINVAL : 0; }

int pthread_cond_init(pthread_cond_t* cond, const pthread_condattr_t* unused) {
    (void)unused;
    *cond = calloc(1, sizeof **cond);
    return *cond ? 0 : ENOMEM;
}

int pthread_cond_destroy(pthread_cond_t* cond) {
    if (*cond) {
        if ((*cond)->made) sysCondDestroy((*cond)->id);
        free(*cond);
    }
    *cond = NULL;
    return 0;
}

// The mutex is held, which guards the making too.
int pthread_cond_wait(pthread_cond_t* cond, pthread_mutex_t* mutex) {
    struct pthread_cond_t_* c = *cond;
    if (!c->made) {
        sys_cond_attr_t attr;
        memset(&attr, 0, sizeof attr);
        attr.attr_pshared = SYS_COND_ATTR_PSHARED;
        if (sysCondCreate(&c->id, made(mutex)->id, &attr)) return EINVAL;
        c->made = 1;
    }
    return sysCondWait(c->id, 0) ? EINVAL : 0;
}

// With no one yet waiting there is no one to tell.
int pthread_cond_signal(pthread_cond_t* cond) {
    if (*cond && (*cond)->made) sysCondSignal((*cond)->id);
    return 0;
}

struct start {
    void* (*run)(void*);
    void* with;
};

static void enter(void* given) {
    struct start s = *(struct start*)given;
    free(given);
    sysThreadExit((u64)(uintptr_t)s.run(s.with));
}

int pthread_create(pthread_t* thread, const pthread_attr_t* unused, void* (*run)(void*), void* with) {
    (void)unused;
    struct start* s = malloc(sizeof *s);
    if (!s) return ENOMEM;
    s->run = run;
    s->with = with;
    sys_ppu_thread_t id;
    if (sysThreadCreate(&id, enter, s, 1001, 0x40000, THREAD_JOINABLE, (char*)"pinmame-posix")) {
        free(s);
        return EAGAIN;
    }
    thread->p = (void*)(uintptr_t)id;
    thread->x = 0;
    return 0;
}

int pthread_join(pthread_t thread, void** result) {
    u64 value = 0;
    if (sysThreadJoin((sys_ppu_thread_t)(uintptr_t)thread.p, &value)) return ESRCH;
    if (result) *result = (void*)(uintptr_t)value;
    return 0;
}

pthread_t pthread_self(void) {
    sys_ppu_thread_t id = 0;
    sysThreadGetId(&id);
    pthread_t thread = {(void*)(uintptr_t)id, 0};
    return thread;
}

int sem_init(sem_t* sem, int pshared, unsigned int value) {
    (void)pshared;
    struct sem_t_* s = malloc(sizeof *s);
    sys_sem_attr_t attr;
    memset(&attr, 0, sizeof attr);
    attr.attr_protocol = SYS_SEM_ATTR_PROTOCOL;
    attr.attr_pshared = SYS_SEM_ATTR_PSHARED;
    if (!s || sysSemCreate(&s->id, &attr, (s32)value, 1 << 16)) {
        free(s);
        errno = ENOSPC;
        return -1;
    }
    *sem = s;
    return 0;
}

int sem_destroy(sem_t* sem) {
    if (*sem) {
        sysSemDestroy((*sem)->id);
        free(*sem);
    }
    *sem = NULL;
    return 0;
}

int sem_post(sem_t* sem) {
    sysSemPost((*sem)->id, 1);
    return 0;
}

// Until a time of day; the console waits for a length of it.
int sem_timedwait(sem_t* sem, const struct timespec* until) {
    u64 seconds = 0, nanoseconds = 0;
    sysGetCurrentTime(&seconds, &nanoseconds);
    long long left = ((long long)until->tv_sec - (long long)seconds) * 1000000 +
                     (until->tv_nsec - (long long)nanoseconds) / 1000;
    // Nothing would be forever, so the shortest there is.
    if (sysSemWait((*sem)->id, left > 0 ? (u64)left : 1)) {
        errno = ETIMEDOUT;
        return -1;
    }
    return 0;
}

long sysconf(int what) {
    if (what == _SC_PAGESIZE) return 4096;
    errno = EINVAL;
    return -1;
}
