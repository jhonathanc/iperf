#ifndef PS3_LOG_HOST_PLATFORM_H
#define PS3_LOG_HOST_PLATFORM_H

#include <pthread.h>
#include <stdint.h>
#include <time.h>

typedef pthread_mutex_t sys_lwmutex_t;

static inline int ps3_mutex_init(sys_lwmutex_t *mutex)
{
    return pthread_mutex_init(mutex, NULL);
}

static inline int sysLwMutexLock(sys_lwmutex_t *mutex, int timeout)
{
    (void)timeout;
    return pthread_mutex_lock(mutex);
}

#define sysLwMutexUnlock pthread_mutex_unlock
#define sysLwMutexDestroy pthread_mutex_destroy

static inline int64_t sysGetSystemTime(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return time.tv_sec * 1000000LL + time.tv_nsec / 1000;
}

#endif
