/*
 * app/clock.h - The host's local time for the emulated clocks.
 *
 * The emulators' clocks count local time from a start the front end gives
 * (their cores never read the host's clock, so runs are reproducible):
 * the host's local time now, as seconds since 1970 (core/date).
 *
 * Thread-safety: may be called from any thread.
 */
#ifndef APP_CLOCK_H
#define APP_CLOCK_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* The host's local time now as seconds since 1970-01-01 00:00; how far it is from UTC (seconds)
 * in `utc_offset` unless NULL. */
int64_t app_local_seconds(int32_t *utc_offset);

CORE_EXTERN_C_END

#endif /* APP_CLOCK_H */
