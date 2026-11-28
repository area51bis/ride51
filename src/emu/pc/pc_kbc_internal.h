/*
 * emu/pc/pc_kbc_internal.h - What the 8042 (pc_kbc.c) and its mouse
 * (pc_kbc_mouse.c) share.
 */
#ifndef EMU_PC_PC_KBC_INTERNAL_H
#define EMU_PC_PC_KBC_INTERNAL_H

#include "emu/pc/pc_kbc.h"

/* Sends the next byte of a device once the output buffer is free. */
void pc_kbc_schedule_send(PcKbc *kbc);

void pc_mouse_init(PcKbc *kbc);
void pc_mouse_reset(PcKbc *kbc);
/* A byte written to the mouse (controller command D4h). */
void pc_mouse_write(PcKbc *kbc, uint8_t value);

#endif /* EMU_PC_PC_KBC_INTERNAL_H */
