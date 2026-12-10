/*
 * emu/m6502/m6502_watch.c - What a debugger watches on a 6502 machine (see m6502_watch.h).
 */
#include "emu/m6502/m6502_watch.h"

static void stop(void *c)
{
    m6502_request_stop((M6502 *)c);
}

void m6502_watches_init(EmuWatches *w, M6502 *c)
{
    emu_watches_init(w, M6502_PAGE_SHIFT, M6502_PAGE_COUNT, stop, c);
}
