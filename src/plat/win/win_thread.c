/*
 * Windows threads: _beginthreadex (the C runtime's, so it sets up its
 * per-thread state), slim reader/writer locks as mutexes and condition
 * variables.
 */
#include "plat/thread.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "plat/win/win_internal.h"

#include <process.h>
#include <stdio.h>

struct PlatThread {
    HANDLE       handle;
    PlatThreadFn fn;
    void        *user;
    int          result;
    char         name[64];
};

struct PlatMutex { SRWLOCK lock; };
struct PlatCond  { CONDITION_VARIABLE cond; };

typedef HRESULT(WINAPI *SetThreadDescriptionFn)(HANDLE, PCWSTR);

/* Names the thread for debuggers (Windows 10 1607 and later; looked up,
 * so older systems run unnamed). */
static void set_name(const char *name)
{
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    FARPROC proc = kernel ? GetProcAddress(kernel, "SetThreadDescription") : NULL;
    SetThreadDescriptionFn set;
    wchar_t *wide;
    if (proc == NULL) {
        return;
    }
    memcpy(&set, &proc, sizeof set);
    wide = win_wide(name);
    set(GetCurrentThread(), wide);
    core_free(wide);
}

static unsigned __stdcall thread_entry(void *arg)
{
    PlatThread *t = (PlatThread *)arg;
    set_name(t->name);
    t->result = t->fn(t->user);
    return 0;
}

PlatThread *plat_thread_create(const char *name, PlatThreadFn fn, void *user, CoreError *err)
{
    PlatThread *t = CORE_NEW(PlatThread);
    t->fn = fn;
    t->user = user;
    snprintf(t->name, sizeof t->name, "%s", name ? name : "thread");
    t->handle = (HANDLE)_beginthreadex(NULL, 0, thread_entry, t, 0, NULL);
    if (t->handle == NULL) {
        win_last_error(err, "cannot create thread", t->name);
        core_free(t);
        return NULL;
    }
    return t;
}

int plat_thread_join(PlatThread *thread)
{
    int result;
    CORE_VERIFY(WaitForSingleObject(thread->handle, INFINITE) == WAIT_OBJECT_0);
    CloseHandle(thread->handle);
    result = thread->result;
    core_free(thread);
    return result;
}

int plat_cpu_count(void)
{
    DWORD n = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return n > 0 ? (int)n : 1;
}

PlatMutex *plat_mutex_create(void)
{
    PlatMutex *m = CORE_NEW(PlatMutex);
    InitializeSRWLock(&m->lock);
    return m;
}

void plat_mutex_destroy(PlatMutex *mutex)
{
    if (mutex) {
        CORE_VERIFY(TryAcquireSRWLockExclusive(&mutex->lock));   /* not still locked */
        ReleaseSRWLockExclusive(&mutex->lock);
        core_free(mutex);
    }
}

void plat_mutex_lock(PlatMutex *mutex)   { AcquireSRWLockExclusive(&mutex->lock); }
void plat_mutex_unlock(PlatMutex *mutex) { ReleaseSRWLockExclusive(&mutex->lock); }

PlatCond *plat_cond_create(void)
{
    PlatCond *c = CORE_NEW(PlatCond);
    InitializeConditionVariable(&c->cond);
    return c;
}

void plat_cond_destroy(PlatCond *cond)
{
    core_free(cond);
}

void plat_cond_wait(PlatCond *cond, PlatMutex *mutex)
{
    CORE_VERIFY(SleepConditionVariableSRW(&cond->cond, &mutex->lock, INFINITE, 0));
}

bool plat_cond_wait_timeout(PlatCond *cond, PlatMutex *mutex, uint64_t timeout_ns)
{
    /* milliseconds, rounded up: never back before the time */
    DWORD ms = (DWORD)CORE_MIN((timeout_ns + 999999u) / 1000000u, (uint64_t)(INFINITE - 1));
    win_fine_timers();
    if (SleepConditionVariableSRW(&cond->cond, &mutex->lock, ms, 0)) {
        return true;
    }
    CORE_VERIFY(GetLastError() == ERROR_TIMEOUT);
    return false;
}

void plat_cond_signal(PlatCond *cond)    { WakeConditionVariable(&cond->cond); }
void plat_cond_broadcast(PlatCond *cond) { WakeAllConditionVariable(&cond->cond); }
