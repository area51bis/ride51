/*
 * plat/thread.h - Threads, mutexes and condition variables (D-006).
 *
 * The threading model is fixed by D-006: UI, one emulation thread per running
 * machine, audio, process I/O and background workers, communicating through
 * queues. These primitives are the building blocks of those queues. Lock-free
 * structures use core/atomic.h instead.
 *
 * Ownership: every create has a matching destroy/join. A thread must be
 * joined exactly once, which also frees it.
 *
 * Thread-safety: as for the underlying OS primitives.
 */
#ifndef PLAT_THREAD_H
#define PLAT_THREAD_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

typedef struct PlatThread PlatThread;
typedef struct PlatMutex  PlatMutex;
typedef struct PlatCond   PlatCond;

typedef int (*PlatThreadFn)(void *user);

/* Starts a thread running fn(user). `name` is shown in debuggers (it may be
 * truncated by the OS). Returns NULL and sets `err` on failure. */
PlatThread *plat_thread_create(const char *name, PlatThreadFn fn, void *user, CoreError *err);

/* Waits for the thread to finish, frees it and returns fn's result. */
int plat_thread_join(PlatThread *thread);

/* Number of logical processors (at least 1). */
int plat_cpu_count(void);

PlatMutex *plat_mutex_create(void);   /* panics if the OS cannot create it */
void       plat_mutex_destroy(PlatMutex *mutex);
void       plat_mutex_lock(PlatMutex *mutex);
void       plat_mutex_unlock(PlatMutex *mutex);

PlatCond *plat_cond_create(void);     /* panics if the OS cannot create it */
void      plat_cond_destroy(PlatCond *cond);
void      plat_cond_wait(PlatCond *cond, PlatMutex *mutex);
/* Returns false on timeout. Spurious wake-ups are possible: always re-check
 * the predicate. */
bool      plat_cond_wait_timeout(PlatCond *cond, PlatMutex *mutex, uint64_t timeout_ns);
void      plat_cond_signal(PlatCond *cond);
void      plat_cond_broadcast(PlatCond *cond);

CORE_EXTERN_C_END

#endif /* PLAT_THREAD_H */
