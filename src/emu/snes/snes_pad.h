/*
 * emu/snes/snes_pad.h - The SNES's controller ports and the 5A22's
 * auto-read (20 §2, D-138).
 *
 * Each port holds a device, a row of a table (none, the standard pad; the
 * mouse, the multitap and the Super Scope later as more rows, 20 §9): a
 * latch line and two data lines read a bit at a time. The standard pad
 * shifts out B, Y, Select, Start, Up, Down, Left, Right, A, X, L, R, four
 * 0s, then 1s, a 1 a button held; while latched it gives B as held now.
 *
 * The latch is 4016h's bit 0 or the auto-read's. The auto-read, when
 * NMITIMEN's bit 0 is set, starts at the vblank's first line, on an edge of
 * the 5A22's 256-cycle divider 130 to 384 master cycles into it: on edges
 * 128 cycles apart it latches the pads, releases them, then reads sixteen
 * bits into JOY1-JOY4 (4218h-421Fh), done 4224 cycles after it began
 * (HVBJOY's bit 0 until then). The machine says when it starts and runs it
 * up to a time before reading or writing what it touches.
 *
 * Thread-safety: none.
 */
#ifndef EMU_SNES_SNES_PAD_H
#define EMU_SNES_SNES_PAD_H

#include "core/defs.h"
#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

/* A standard pad's buttons: bit i is the i-th bit it shifts out. */
enum {
    SNES_PAD_B, SNES_PAD_Y, SNES_PAD_SELECT, SNES_PAD_START, SNES_PAD_UP, SNES_PAD_DOWN,
    SNES_PAD_LEFT, SNES_PAD_RIGHT, SNES_PAD_A, SNES_PAD_X, SNES_PAD_L, SNES_PAD_R,
    SNES_PAD_BUTTONS
};

/* The devices a port takes (the table's rows). */
typedef enum SnesPortDevice {
    SNES_PORT_NONE,
    SNES_PORT_PAD,
    SNES_PORT_DEVICES
} SnesPortDevice;

#define SNES_PORTS 2u

typedef struct SnesPort {
    SnesPortDevice device;
    uint16_t       held;       /* the buttons held now (SNES_PAD_*'s bits) */
    uint16_t       shifted;    /* what the latch took, shifted out from bit 0 */
    unsigned       count;      /* bits shifted out since the latch fell (16: 1s from then) */
    bool           latched;
    uint16_t       ways;       /* the directions the last latch took */
    bool           up_down, left_right;   /* both of the pair held at the last latch */
} SnesPort;

typedef struct SnesPads {
    SnesPort port[SNES_PORTS];
    bool     cpu_latch;        /* 4016h's bit 0 */
    bool     auto_latch;       /* the auto-read's */
    bool     poll;             /* NMITIMEN's bit 0 */
    unsigned step;             /* the auto-read's next edge: 0-33 at `next`; 34: none */
    EmuTime  next;
    uint8_t  data[SNES_PORTS]; /* the data lines read on the last even edge */
    uint16_t joy[4];           /* JOY1-JOY4 */
} SnesPads;

/* The ports empty, no auto-read running, the latches low. */
void snes_pads_init(SnesPads *pads);

/* The reset: the latches low, the auto-read off; each port's device and buttons kept. */
void snes_pads_reset(SnesPads *pads);

/* Port `port`'s device (its state reset) and the buttons held on it. */
void snes_pads_connect(SnesPads *pads, unsigned port, SnesPortDevice device);
void snes_pads_hold(SnesPads *pads, unsigned port, uint16_t held);

/* An auto-read beginning at `at` (an edge of the divider), if NMITIMEN allows it then. */
void snes_pads_start(SnesPads *pads, EmuTime at);

/* The auto-read's edges up to `now`. */
void snes_pads_run(SnesPads *pads, EmuTime now);

/* 4016h written (bit 0: the latch); NMITIMEN's bit 0 written. Both after snes_pads_run. */
void snes_pads_write_latch(SnesPads *pads, uint8_t value);
void snes_pads_set_poll(SnesPads *pads, bool on);

/* A read of port `port`'s data lines (4016h, 4017h): bits 0 and 1, the bits shifted. */
uint8_t snes_pads_read(SnesPads *pads, unsigned port);

/* Whether the auto-read is running (HVBJOY's bit 0). */
bool snes_pads_busy(const SnesPads *pads);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_PAD_H */
