/*
 * emu/m68k/m68k_watch.c - What a debugger watches on a 68000 machine (see m68k_watch.h).
 */
#include "emu/m68k/m68k_watch.h"

static void stop(void *c)
{
    m68k_request_stop((M68k *)c);
}

void m68k_watches_init(EmuWatches *w, M68k *c)
{
    emu_watches_init(w, M68K_PAGE_SHIFT, M68K_PAGE_COUNT, stop, c);
}
