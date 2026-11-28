/*
 * Windows time: the performance counter for monotonic time, a
 * high-resolution waitable timer for sleeping (Windows 10 1803 and later;
 * Sleep's milliseconds before), the precise system time for the wall clock.
 */
#include "plat/time.h"

#include "core/assert.h"
#include "plat/win/win_internal.h"

#include <mmsystem.h>
#include <string.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#  define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

static LONGLONG performance_frequency(void)
{
    static LONGLONG frequency;   /* fixed at boot: a race writes the same value */
    if (frequency == 0) {
        LARGE_INTEGER f;
        CORE_VERIFY(QueryPerformanceFrequency(&f));
        frequency = f.QuadPart;
    }
    return frequency;
}

static INIT_ONCE g_fine_timers = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK begin_fine_timers(PINIT_ONCE once, PVOID parameter, PVOID *context)
{
    CORE_UNUSED(once);
    CORE_UNUSED(parameter);
    CORE_UNUSED(context);
    timeBeginPeriod(1);   /* ended by the system when the process ends */
    return TRUE;
}

void win_fine_timers(void)
{
    InitOnceExecuteOnce(&g_fine_timers, begin_fine_timers, NULL, NULL);
}

uint64_t plat_time_ns(void)
{
    LARGE_INTEGER counter;
    uint64_t frequency = (uint64_t)performance_frequency();
    uint64_t ticks;

    QueryPerformanceCounter(&counter);
    ticks = (uint64_t)counter.QuadPart;
    /* in two parts, so ticks * 1e9 never overflows */
    return ticks / frequency * 1000000000u + ticks % frequency * 1000000000u / frequency;
}

void plat_sleep_ns(uint64_t ns)
{
    HANDLE timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_ALL_ACCESS);
    if (timer != NULL) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)CORE_MIN(ns / 100u + (ns % 100u != 0), (uint64_t)INT64_MAX);
        if (SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) {
            WaitForSingleObject(timer, INFINITE);
            CloseHandle(timer);
            return;
        }
        CloseHandle(timer);
    }
    win_fine_timers();
    Sleep((DWORD)CORE_MIN((ns + 999999u) / 1000000u, (uint64_t)(INFINITE - 1)));
}

static void fill_date_time(const SYSTEMTIME *st, PlatDateTime *out)
{
    out->year = st->wYear;
    out->month = st->wMonth;
    out->day = st->wDay;
    out->hour = st->wHour;
    out->minute = st->wMinute;
    out->second = st->wSecond;
    out->millisecond = st->wMilliseconds;
}

int64_t plat_unix_time_ns(void)
{
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    return win_unix_ns_of(ft);
}

void plat_local_time(PlatDateTime *out)
{
    plat_local_time_of(plat_unix_time_ns(), out);
}

void plat_local_time_of(int64_t unix_ns, PlatDateTime *out)
{
    FILETIME ft = win_filetime_of(unix_ns);
    SYSTEMTIME utc, local;
    if (!FileTimeToSystemTime(&ft, &utc) || !SystemTimeToTzSpecificLocalTime(NULL, &utc, &local)) {
        memset(out, 0, sizeof *out);   /* before 1601: nothing to show */
        return;
    }
    fill_date_time(&local, out);
}
