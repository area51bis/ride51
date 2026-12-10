#if defined(__linux__)
#  define _GNU_SOURCE        /* pthread_setname_np */
#else
#  define _DARWIN_C_SOURCE   /* pthread_setname_np, pthread_cond_timedwait_relative_np */
#endif

#include "plat/thread.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "plat/posix/posix_error.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

struct PlatThread {
    pthread_t    handle;
    PlatThreadFn fn;
    void        *user;
    int          result;
    char         name[16];   /* Linux limit: 15 chars + NUL */
};

struct PlatMutex { pthread_mutex_t m; };
struct PlatCond  { pthread_cond_t c; };

static void *thread_entry(void *arg)
{
    PlatThread *t = (PlatThread *)arg;
#if defined(__APPLE__)
    pthread_setname_np(t->name);   /* macOS names only the calling thread */
#else
    pthread_setname_np(pthread_self(), t->name);
#endif
    t->result = t->fn(t->user);
    return NULL;
}

PlatThread *plat_thread_create(const char *name, PlatThreadFn fn, void *user, CoreError *err)
{
    PlatThread *t = CORE_NEW(PlatThread);
    int rc;

    t->fn = fn;
    t->user = user;
    snprintf(t->name, sizeof t->name, "%s", name ? name : "thread");
    rc = pthread_create(&t->handle, NULL, thread_entry, t);
    if (rc != 0) {
        posix_error(err, rc, "cannot create thread", t->name);
        core_free(t);
        return NULL;
    }
    return t;
}

int plat_thread_join(PlatThread *thread)
{
    int result;
    CORE_VERIFY(pthread_join(thread->handle, NULL) == 0);
    result = thread->result;
    core_free(thread);
    return result;
}

int plat_cpu_count(void)
{
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
}

PlatMutex *plat_mutex_create(void)
{
    PlatMutex *m = CORE_NEW(PlatMutex);
    CORE_VERIFY(pthread_mutex_init(&m->m, NULL) == 0);
    return m;
}

void plat_mutex_destroy(PlatMutex *mutex)
{
    if (mutex) {
        CORE_VERIFY(pthread_mutex_destroy(&mutex->m) == 0);   /* fails if still locked */
        core_free(mutex);
    }
}

void plat_mutex_lock(PlatMutex *mutex)   { CORE_VERIFY(pthread_mutex_lock(&mutex->m) == 0); }
void plat_mutex_unlock(PlatMutex *mutex) { CORE_VERIFY(pthread_mutex_unlock(&mutex->m) == 0); }

PlatCond *plat_cond_create(void)
{
    PlatCond *c = CORE_NEW(PlatCond);
    pthread_condattr_t attr;

    /* Timed waits use the monotonic clock, immune to wall-clock changes (macOS waits for a
     * relative time instead: plat_cond_wait_timeout). */
    CORE_VERIFY(pthread_condattr_init(&attr) == 0);
#if !defined(__APPLE__)
    CORE_VERIFY(pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0);
#endif
    CORE_VERIFY(pthread_cond_init(&c->c, &attr) == 0);
    pthread_condattr_destroy(&attr);
    return c;
}

void plat_cond_destroy(PlatCond *cond)
{
    if (cond) {
        CORE_VERIFY(pthread_cond_destroy(&cond->c) == 0);
        core_free(cond);
    }
}

void plat_cond_wait(PlatCond *cond, PlatMutex *mutex)
{
    CORE_VERIFY(pthread_cond_wait(&cond->c, &mutex->m) == 0);
}

bool plat_cond_wait_timeout(PlatCond *cond, PlatMutex *mutex, uint64_t timeout_ns)
{
#if defined(__APPLE__)
    struct timespec wait;
    int rc;

    wait.tv_sec = (time_t)(timeout_ns / 1000000000u);
    wait.tv_nsec = (long)(timeout_ns % 1000000000u);
    rc = pthread_cond_timedwait_relative_np(&cond->c, &mutex->m, &wait);
#else
    struct timespec deadline;
    uint64_t nsec;
    int rc;

    CORE_VERIFY(clock_gettime(CLOCK_MONOTONIC, &deadline) == 0);
    nsec = (uint64_t)deadline.tv_nsec + timeout_ns % 1000000000u;
    deadline.tv_sec += (time_t)(timeout_ns / 1000000000u + nsec / 1000000000u);
    deadline.tv_nsec = (long)(nsec % 1000000000u);
    rc = pthread_cond_timedwait(&cond->c, &mutex->m, &deadline);
#endif
    CORE_VERIFY(rc == 0 || rc == ETIMEDOUT);
    return rc == 0;
}

void plat_cond_signal(PlatCond *cond)    { CORE_VERIFY(pthread_cond_signal(&cond->c) == 0); }
void plat_cond_broadcast(PlatCond *cond) { CORE_VERIFY(pthread_cond_broadcast(&cond->c) == 0); }
