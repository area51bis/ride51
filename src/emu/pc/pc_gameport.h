/*
 * emu/pc/pc_gameport.h - The game port (D-112): port 201h, two joysticks of two axes and two
 * buttons each, as IBM's game control adapter.
 *
 * A write to 201h fires the four one-shots; each axis's bit (bits 0-3: joystick A's X and Y,
 * B's X and Y) reads 1 until its time is over, 24.2 us + 0.011 us an ohm of its
 * potentiometer (0-100 kohm: 24.2 to 1124 us), computed from the CPU's clock when it is
 * read. Bits 4-7 are the buttons (A's 1 and 2, B's 1 and 2), 0 while pressed. A joystick not
 * connected keeps its axes' bits at 1 (a program that waits for them gives up) and its
 * buttons up.
 *
 * Thread-safety: the machine's thread.
 */
#ifndef EMU_PC_PC_GAMEPORT_H
#define EMU_PC_PC_GAMEPORT_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define PC_GAMEPORT_STICKS 2
#define PC_GAMEPORT_AXIS_MAX 32767   /* an axis's ends: -max (left, up) to max */

typedef struct PcGameStick {
    bool    connected;
    int16_t x, y;       /* -PC_GAMEPORT_AXIS_MAX..PC_GAMEPORT_AXIS_MAX, 0 the middle */
    uint8_t buttons;    /* bit 0 button 1, bit 1 button 2: pressed */
} PcGameStick;

typedef struct PcGameport {
    PcGameStick stick[PC_GAMEPORT_STICKS];
    uint64_t    fired;   /* the CPU's cycle of the last write */
    uint64_t    hz;      /* the CPU's clock */
} PcGameport;

void pc_gameport_init(PcGameport *port, uint64_t cpu_hz);
/* The one-shots run out (power-on). */
void pc_gameport_reset(PcGameport *port);

/* Port 201h at CPU cycle `now`. */
uint8_t pc_gameport_read(const PcGameport *port, uint64_t now);
void    pc_gameport_write(PcGameport *port, uint64_t now);

/* An axis's one-shot time in microseconds (its potentiometer's), for the BIOS's INT 15h
 * AH=84h. */
unsigned pc_gameport_axis_us(int16_t axis);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_GAMEPORT_H */
