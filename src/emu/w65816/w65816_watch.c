/*
 * emu/w65816/w65816_watch.c - What a debugger watches on a 65816 machine (see
 * w65816_watch.h).
 */
#include "emu/w65816/w65816_watch.h"

static void stop(void *c)
{
    w65816_request_stop((W65816 *)c);
}

void w65816_watches_init(EmuWatches *w, W65816 *c)
{
    emu_watches_init(w, W65816_PAGE_SHIFT, W65816_PAGE_COUNT, stop, c);
}
