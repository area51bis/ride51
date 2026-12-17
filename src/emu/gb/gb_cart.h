/*
 * emu/gb/gb_cart.h - The Game Boy's cartridges: the header, the MBCs as
 * a table, the MBC3's clock, battery RAM (23 §5, D-147).
 *
 * A file (.gb, .gbc) is the ROM itself; its header (0100h-014Fh) gives
 * the title, the Color's flag, the cartridge's type (the MBC, RAM,
 * battery, clock, rumble: a row of a table), the ROM's and RAM's sizes
 * and two checksums (kept, never refused). The ROM is kept rounded up to
 * a power of two (repeated), so a bank beyond it wraps as the address
 * lines do.
 *
 * The MBC is a row of a table (its name, its start, its registers'
 * writes at 0000h-7FFFh, its RAM area's reads and writes where they are
 * not plain RAM). After any write the machine maps again what it says:
 * the 16 KB ROM banks at 0000h and 4000h (`rom0`, `romx`: offsets in the
 * ROM) and, while `ram_plain`, the 8 KB of RAM at A000h (`ramx`); else
 * A000h-BFFFh goes to ram_read and ram_write (disabled: FFh; the MBC2's
 * 4-bit RAM; the MBC3's clock).
 *
 * - None: 32 KB, optional RAM (always enabled).
 * - MBC1: RAMG, BANK1 (5 bits, 0 read as 1), BANK2 (2 bits), MODE (BANK2
 *   on 0000h and the RAM too); the 1 MB multicarts (MBC1M, known by a
 *   second Nintendo logo at 40104h) with BANK1's 4 bits.
 * - MBC2: RAMG or ROMB by the address's bit 8; 512 × 4 bits of RAM
 *   (reads with the high nibble set), mirrored through A000h-BFFFh.
 * - MBC3: RAMG, ROMB (7 bits, 0 read as 1), the RAM bank (0-3) or a
 *   clock register (08h-0Ch), the latch (00h then 01h); the clock counts
 *   emulated time (32 768 Hz: 128 dots a tick) and is kept with the RAM
 *   in the format other emulators share (48 bytes after it: the
 *   registers, the latched ones, the Unix time of the save).
 * - MBC5: RAMG (0Ah), ROMB (9 bits, 0 allowed), RAMB (4 bits; with
 *   rumble, 3 and the motor's bit).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_GB_GB_CART_H
#define EMU_GB_GB_CART_H

#include "core/status.h"
#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define GB_ROM_BANK   0x4000u
#define GB_RAM_BANK   0x2000u
#define GB_CART_MAX   (8u * 1024u * 1024u)   /* the largest ROM taken */
#define GB_HEADER_END 0x0150u
#define GB_RTC_REGS   5u
#define GB_RTC_KEPT   48u                    /* the clock's bytes after the RAM */
#define GB_DOTS_HZ    4194304u               /* the dot clock: EmuTime's ticks */

typedef struct GbCart GbCart;

/* An MBC, as data. */
typedef struct GbMbc {
    const char *name;                        /* "MBC1" */
    /* Its registers at power on (the banks set). */
    void    (*reset)(GbCart *cart);
    /* A write to 0000h-7FFFh. NULL: none (ROM only). */
    void    (*write)(GbCart *cart, uint16_t address, uint8_t value, EmuTime now);
    /* A000h-BFFFh while not `ram_plain`. */
    uint8_t (*ram_read)(GbCart *cart, uint16_t address, EmuTime now);
    void    (*ram_write)(GbCart *cart, uint16_t address, uint8_t value, EmuTime now);
} GbMbc;

/* The MBC3's clock: seconds, minutes, hours, the day's low byte, the day's high bit with
 * the halt and carry bits; what the latch holds; the time it has counted to. */
typedef struct GbRtc {
    uint8_t reg[GB_RTC_REGS];
    uint8_t latched[GB_RTC_REGS];
    uint8_t latch;          /* the last byte written to 6000h */
    uint32_t sub;           /* dots into the current second */
    EmuTime  at;            /* the emulated time `reg` and `sub` are of */
} GbRtc;

struct GbCart {
    const GbMbc *mbc;
    uint8_t  *rom;          /* rom_mask + 1 bytes */
    uint32_t  rom_mask;
    uint32_t  rom_size;     /* the file's */
    uint8_t  *ram;          /* ram_size bytes, or NULL */
    uint32_t  ram_size;
    uint8_t   type;         /* the header's 0147h */
    uint8_t   cgb;          /* the header's 0143h */
    bool      battery, has_rtc, rumble, multicart;
    bool      header_ok, global_ok;   /* the checksums */
    char      title[17];
    /* What the machine maps (gb_cart.h's head). */
    uint32_t  rom0, romx, ramx;
    bool      ram_plain;
    bool      motor;        /* the rumble's motor */
    uint8_t   reg[4];       /* the MBC's registers, as its code names them */
    GbRtc     rtc;
};

/* A cartridge from a file's bytes, its MBC reset. False with why in `error` (too short,
 * too big, an unknown type). The bytes are copied. */
CoreStatus gb_cart_open(GbCart *cart, const uint8_t *bytes, size_t size, CoreError *error);

/* Its memory freed; a zeroed cart (closed, or never opened) is ignored. */
void gb_cart_close(GbCart *cart);

/* The MBC's start (power on). */
void gb_cart_reset(GbCart *cart);

/* A CPU write to 0000h-7FFFh at `now`. */
CORE_INLINE void gb_cart_write(GbCart *cart, uint16_t address, uint8_t value, EmuTime now)
{
    if (cart->mbc->write != NULL) {
        cart->mbc->write(cart, address, value, now);
    }
}

/* Moved to another machine's time: its clock counted to `from` (the old machine's now), then
 * going on from `to` (the new one's). */
void gb_cart_retime(GbCart *cart, EmuTime from, EmuTime to);

/* What its battery keeps: the RAM, then the clock's 48 bytes (gb_cart_kept_size; 0:
 * nothing), the clock counted to `now` and saved with `unix_time` (the host's seconds).
 * Taken back: false if the size is neither the RAM's nor the RAM's and the clock's; the
 * clock moved on by the seconds since its save. */
size_t gb_cart_kept_size(const GbCart *cart);
void   gb_cart_kept(GbCart *cart, uint8_t *out, EmuTime now, uint64_t unix_time);
bool   gb_cart_take_kept(GbCart *cart, const uint8_t *bytes, size_t size, EmuTime now,
                         uint64_t unix_time);

CORE_EXTERN_C_END

#endif /* EMU_GB_GB_CART_H */
