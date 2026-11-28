#define _POSIX_C_SOURCE 200809L

#include "plat/time.h"

#include "core/assert.h"

#include <errno.h>
#include <time.h>

uint64_t plat_time_ns(void)
{
    struct timespec ts;
    CORE_VERIFY(clock_gettime(CLOCK_MONOTONIC, &ts) == 0);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

void plat_sleep_ns(uint64_t ns)
{
    struct timespec req, rem;
    req.tv_sec = (time_t)(ns / 1000000000u);
    req.tv_nsec = (long)(ns % 1000000000u);
    while (nanosleep(&req, &rem) != 0 && errno == EINTR) {
        req = rem;   /* resume after a signal */
    }
}

static void fill_date_time(time_t seconds, long nanoseconds, PlatDateTime *out)
{
    struct tm tm;

    localtime_r(&seconds, &tm);
    out->year = tm.tm_year + 1900;
    out->month = tm.tm_mon + 1;
    out->day = tm.tm_mday;
    out->hour = tm.tm_hour;
    out->minute = tm.tm_min;
    out->second = tm.tm_sec;
    out->millisecond = (int)(nanoseconds / 1000000);
}

int64_t plat_unix_time_ns(void)
{
    struct timespec ts;

    CORE_VERIFY(clock_gettime(CLOCK_REALTIME, &ts) == 0);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

void plat_local_time(PlatDateTime *out)
{
    struct timespec ts;

    CORE_VERIFY(clock_gettime(CLOCK_REALTIME, &ts) == 0);
    fill_date_time(ts.tv_sec, ts.tv_nsec, out);
}

void plat_local_time_of(int64_t unix_ns, PlatDateTime *out)
{
    int64_t seconds = unix_ns / 1000000000;
    int64_t nanoseconds = unix_ns % 1000000000;

    if (nanoseconds < 0) {   /* before 1970: keep the remainder positive */
        nanoseconds += 1000000000;
        seconds--;
    }
    fill_date_time((time_t)seconds, (long)nanoseconds, out);
}
