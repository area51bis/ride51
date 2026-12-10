/*
 * app/clock.c - The host's local time (see clock.h).
 */
#include "app/clock.h"

#include "core/date.h"
#include "plat/time.h"

#include <string.h>

int64_t app_local_seconds(int32_t *utc_offset)
{
    PlatDateTime now;
    CoreDate t;
    int64_t unix_seconds = plat_unix_time_ns() / 1000000000;
    int64_t local;
    plat_local_time(&now);
    memset(&t, 0, sizeof t);
    t.year = now.year;
    t.month = (unsigned)now.month;
    t.day = (unsigned)now.day;
    t.hour = (unsigned)now.hour;
    t.minute = (unsigned)now.minute;
    t.second = (unsigned)now.second;
    local = core_date_to_seconds(&t);
    if (utc_offset != NULL) {
        *utc_offset = (int32_t)(local - unix_seconds);
    }
    return local;
}
