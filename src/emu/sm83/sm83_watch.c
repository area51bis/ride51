/*
 * emu/sm83/sm83_watch.c - What a debugger watches on an SM83 machine (see sm83_watch.h).
 */
#include "emu/sm83/sm83_watch.h"

static void stop(void *c)
{
    sm83_request_stop((Sm83 *)c);
}

void sm83_watches_init(EmuWatches *w, Sm83 *c)
{
    emu_watches_init(w, SM83_PAGE_SHIFT, SM83_PAGE_COUNT, stop, c);
}
