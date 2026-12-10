/*
 * emu/z80/z80_watch.c - What a debugger watches on a Z80 machine (see z80_watch.h).
 */
#include "emu/z80/z80_watch.h"

static void stop(void *z)
{
    z80_request_stop((Z80 *)z);
}

void z80_watches_init(EmuWatches *w, Z80 *z)
{
    emu_watches_init(w, Z80_PAGE_SHIFT, Z80_PAGE_COUNT, stop, z);
}
