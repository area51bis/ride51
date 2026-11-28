/*
 * plat/time.h - Monotonic time, sleeping and wall-clock time.
 *
 * plat_time_ns is monotonic and unaffected by wall-clock changes. Use it for
 * all durations and pacing. Wall-clock time is only for display and logs.
 *
 * Thread-safety: all functions may be called from any thread.
 */
#ifndef PLAT_TIME_H
#define PLAT_TIME_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* Monotonic nanoseconds since an unspecified start point. */
uint64_t plat_time_ns(void);

/* Sleeps for at least `ns` nanoseconds (OS scheduling granularity applies). */
void plat_sleep_ns(uint64_t ns);

typedef struct PlatDateTime {
    int year, month, day;          /* month 1-12, day 1-31 */
    int hour, minute, second;
    int millisecond;
} PlatDateTime;

/* Wall-clock time: ns since the Unix epoch (UTC). */
int64_t plat_unix_time_ns(void);

/* Current local wall-clock time. */
void plat_local_time(PlatDateTime *out);

/* Local wall-clock time of `unix_ns` (ns since the Unix epoch, as in
 * PlatFileInfo.mtime_ns). */
void plat_local_time_of(int64_t unix_ns, PlatDateTime *out);

CORE_EXTERN_C_END

#endif /* PLAT_TIME_H */
