/*
 * emu/bios/bios.h - The HLE BIOS of the PC (07 §7, D-004, D-005, D-048
 * step 2).
 *
 * Our own BIOS, written in C and reached from a 64 KB ROM of small stubs:
 * each interrupt vector points at a stub that runs the trap instruction,
 * so programs that hook a vector and chain to the old one work as on a
 * real PC, and the entry points sit at the addresses of the IBM AT BIOS
 * (F000:E05B, E987, F065, ...) for the programs that call them directly.
 * Interrupt handlers that must call other vectors (INT 08h calls INT 1Ch,
 * INT 09h calls INT 15h/4Fh, 1Bh and 05h) are real x86 code around their
 * trap. A service that waits (a key, a delay) halts the CPU with
 * interrupts on and looks again after each interrupt, so time and devices
 * go on while it waits.
 *
 * The BIOS drives the hardware through its ports (PIC, PIT, RTC, VGA
 * registers), as a real one does, and keeps the BIOS data area at 0040:0000
 * up to date, so programs that read it or bypass the BIOS see consistent
 * state.
 *
 * Services: INT 05h, 08h, 09h, 10h (text modes), 11h, 12h, 13h (no disks),
 * 14h, 15h, 16h, 17h, 18h, 19h, 1Ah, 70h and the unexpected-interrupt
 * handlers; the POST with the AT's shutdown codes. The details and limits
 * of each are in bios_*.c and docs/status.md.
 */
#ifndef EMU_BIOS_BIOS_H
#define EMU_BIOS_BIOS_H

#include "emu/pc/pc_machine.h"

CORE_EXTERN_C_BEGIN

typedef struct Bios Bios;

/* What INT 19h does: the DOS layer loads its kernel there. Without it the
 * BIOS reports that there is no boot device and stops the machine. */
typedef void (*BiosBootFn)(void *user, PcMachine *machine);

/* Installs the BIOS in `machine` (its ROM, traps and power-on), which must
 * outlive it, and powers the machine on. */
Bios *bios_create(PcMachine *machine);
void  bios_destroy(Bios *bios);

void bios_set_boot(Bios *bios, BiosBootFn fn, void *user);

/* True while `vector` still points at the BIOS's own handler (nobody has
 * hooked it), so a layer above may call the service in C instead of
 * through the vector. */
bool bios_vector_is_own(const Bios *bios, unsigned vector);

/* Types a character (code page 437) on the keyboard, by the keys of the
 * layout loaded (Shift, Ctrl, AltGr held, a dead key first, as needed;
 * CR and LF are Enter), when the keyboard has sent the previous one and
 * the BIOS's buffer has room, so typed text is not lost; false when the
 * caller should try again later (or the character has no key). Each key
 * is held 1/16 s and let go 1/32 s before the next, as a person types:
 * programs that read which keys are down see it. */
bool bios_type(Bios *bios, uint8_t ascii);

/* The keyboard layouts INT 09h knows (07 §7): MS-DOS's KEYB codes (US,
 * UK, SP, LA, FR, GR, IT, PO) and their countries. The DOS's KEYB loads
 * one; the POST loads US. */
size_t      bios_layout_count(void);
const char *bios_layout_id(size_t index);
const char *bios_layout_name(size_t index);
/* Loads the layout `id` (any case); false if there is none. */
bool        bios_set_layout(Bios *bios, const char *id);
/* The layout loaded: its code and KEYB's keyboard ID. */
const char *bios_layout(const Bios *bios);
unsigned    bios_layout_keyboard_id(const Bios *bios);

/* INT 10h AH=0Eh (teletype on the active page) called from C. */
void bios_teletype(Bios *bios, uint8_t ch);

/* What a mouse driver's INT 15h calls do to take the pointing device:
 * packages of 3 bytes (C205h), the handler at seg:offset (C207h), enabled
 * (C200h). False if there is no pointing device. */
bool bios_mouse_attach(Bios *bios, uint16_t seg, uint16_t offset);

/* The A20 gate through port 92h, as INT 15h/2400h and 2401h switch it. */
void bios_set_a20(Bios *bios, bool enabled);

/* An extended memory manager (the DOS's XMS driver) owns the memory above
 * 1 MB: INT 15h/88h and E801h report none left, as HIMEM's hook of INT 15h
 * makes them do. The memory map of E820h does not change. */
void bios_claim_extended(Bios *bios);

/* The ROM's segment, where the BIOS's handlers are. */
#define BIOS_SEG 0xF000u

/* Part of the ROM the BIOS leaves free for the layers above (the DOS's
 * stubs), as offsets in segment F000h. It is cleared at power-on. */
#define BIOS_ROM_FREE_FIRST 0x2000u
#define BIOS_ROM_FREE_LAST  0xB7FFu

/* Trap numbers the BIOS serves; other layers use numbers above. */
#define BIOS_TRAP_FIRST 0x0000u
#define BIOS_TRAP_LAST  0x02FFu

CORE_EXTERN_C_END

#endif /* EMU_BIOS_BIOS_H */
