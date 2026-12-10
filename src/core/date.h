/*
 * core/date.h - The civil calendar (proleptic Gregorian): a date and time
 * from seconds since 1970-01-01 00:00 and back, for the emulated clocks and
 * the DOS's file dates.
 *
 * Seconds carry no time zone: the clocks count local time (the host's,
 * as the front ends give it).
 *
 * Thread-safety: reentrant.
 */
#ifndef CORE_DATE_H
#define CORE_DATE_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef struct CoreDate {
    int      year;
    unsigned month, day, hour, minute, second;   /* month 1-12, day 1-31 */
    unsigned weekday;                            /* 0 = Sunday */
} CoreDate;

void    core_date_from_seconds(int64_t seconds, CoreDate *out);
/* `date`'s seconds (its weekday not read). */
int64_t core_date_to_seconds(const CoreDate *date);

CORE_EXTERN_C_END

#endif /* CORE_DATE_H */
