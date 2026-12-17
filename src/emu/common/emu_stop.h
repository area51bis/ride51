/*
 * emu/common/emu_stop.h - Why a machine's run returned, whatever the machine (each one's
 * xx_machine_run until a time of its own).
 */
#ifndef EMU_COMMON_EMU_STOP_H
#define EMU_COMMON_EMU_STOP_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef enum EmuStop {
    EMU_STOP_TIME,       /* it reached the time asked */
    EMU_STOP_BREAK,      /* a breakpoint, before its instruction */
    EMU_STOP_REQUEST,    /* the machine's request_stop */
    EMU_STOP_WATCH,      /* after an instruction that met a watch (the machine's watch_hit) */
    EMU_STOP_OTHER_CPU   /* another CPU of the machine (the Mega Drive's Z80) at a breakpoint,
                          * a watch or its step's end */
} EmuStop;

/* A CPU's run cut short, as a machine's: at a breakpoint (`mark`), after an instruction that met
 * a watch (`watched`), else asked to. */
CORE_INLINE EmuStop emu_stop_of(bool mark, bool watched)
{
    return mark ? EMU_STOP_BREAK : watched ? EMU_STOP_WATCH : EMU_STOP_REQUEST;
}

CORE_EXTERN_C_END

#endif /* EMU_COMMON_EMU_STOP_H */
