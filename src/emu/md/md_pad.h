/*
 * emu/md/md_pad.h - The Mega Drive's pads in control ports 1 and 2, and
 * the J-Cart's 3 and 4 (21 §1, D-149 step 6; md_cart.h).
 *
 * A pad answers on the port's pins 0-5, low when a button is held, by its
 * TH pin (6, the console's output; pulled up when the port takes it in):
 *   TH high  Up Down Left Right B C
 *   TH low   Up Down 0    0     A Start
 * The six-button pad counts TH's changes: on the third time TH goes low
 * its pins 0-3 read 0, the high after it gives Z Y X Mode in their place,
 * the fourth low reads 1s there; the count starts again 1.5 ms after TH
 * last changed (Sega's six-button pad notes, as games use it).
 *
 * Thread-safety: none; the machine's thread.
 */
#ifndef EMU_MD_MD_PAD_H
#define EMU_MD_MD_PAD_H

CORE_EXTERN_C_BEGIN

/* What a pad holds: a bit a button (the front's table in this order). */
#define MD_PAD_UP    0x001u
#define MD_PAD_DOWN  0x002u
#define MD_PAD_LEFT  0x004u
#define MD_PAD_RIGHT 0x008u
#define MD_PAD_A     0x010u
#define MD_PAD_B     0x020u
#define MD_PAD_C     0x040u
#define MD_PAD_START 0x080u
#define MD_PAD_X     0x100u
#define MD_PAD_Y     0x200u
#define MD_PAD_Z     0x400u
#define MD_PAD_MODE  0x800u

/* The pins a port reads with nothing in it: pulled up. */
#define MD_PAD_PINS 0x7Fu

/* What a port's pins read from its pad (MD_PAD_PINS with none), TH at `th` (high: true). */
uint8_t md_pad_pins(const MdMachine *m, unsigned port, bool th, EmuTime now);

/* The port's TH driven to `th` at `now` (the six-button pad's count). */
void md_pad_th(MdMachine *m, unsigned port, bool th, EmuTime now);

/* The pad in port `port` (0, 1): its kind, and what it holds (MD_PAD_* bits). */
void md_machine_set_pad_type(MdMachine *m, unsigned port, MdPadType type);
void md_machine_set_pad(MdMachine *m, unsigned port, unsigned held);

CORE_EXTERN_C_END

#endif /* EMU_MD_MD_PAD_H */
