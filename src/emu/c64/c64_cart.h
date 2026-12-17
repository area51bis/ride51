/*
 * emu/c64/c64_cart.h - Cartridges on the C64's expansion port (19 §9, D-137).
 *
 * A cartridge drives /EXROM and /GAME (the PLA's map: 8 KB, 16 KB, Ultimax),
 * puts its ROM at 8000h (ROML) and A000h or E000h (ROMH), and sees the
 * expansion port's I/O 1 (DE00h-DEFFh) and I/O 2 (DF00h-DFFFh): most switch
 * their banks there. CRT files hold them: a header (the hardware's type, the
 * lines, a name) and CHIP packets (ROM, RAM or flash; a bank, a load address,
 * 4, 8 or 16 KB). Each type is a row of a table (c64_cart_types.c): its
 * reset, its I/O, its reads and writes where it asks for them, its freeze
 * button.
 *
 * The machine maps cart->roml and cart->romh straight into the CPU's pages;
 * where one is NULL, or roml_writes / romh_writes asks, the CPU's accesses
 * come to c64_cart_read / c64_cart_write (Ultimax's holes too). After any
 * call, cart->changed says the map is to be made again.
 *
 * Ownership: a cartridge owns its banks (c64_cart_close). Thread-safety:
 * none.
 */
#ifndef EMU_C64_C64_CART_H
#define EMU_C64_C64_CART_H

#include "core/status.h"
#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define C64_CART_BANK     0x2000u    /* 8 KB: a ROML's or a ROMH's */
#define C64_CART_MAX_BANK 256u
#define C64_CART_RAM      0x8000u    /* the most a cartridge has (Retro Replay's 32 KB) */

/* A flash chip (AM29F040, 512 KB), as EasyFlash has two: its commands. Its 8 KB banks lie
 * `stride` bytes apart (the cartridge's banks: a ROML, a ROMH). */
typedef struct C64Flash {
    uint8_t *data;
    uint32_t size;
    uint32_t stride;
    uint8_t  step;               /* where in a command's unlock cycles */
    uint8_t  mode;               /* reading, autoselect, programming a byte, erasing */
} C64Flash;

struct C64Cart;

/* A kind of cartridge, by the CRT's hardware type. */
typedef struct C64CartType {
    uint16_t    id;
    const char *name;
    uint16_t    banks;            /* the banks it has whatever the file holds (0: the file's) */
    bool        flash;            /* its ROML and ROMH are flash chips (c64_flash) */
    /* The lines, banks and registers at power and /RESET. */
    void (*reset)(struct C64Cart *cart, EmuTime now);
    /* I/O 1 and 2 (DE00h-DFFFh); a read false leaves the open bus (`*value` holds it on the
     * way in, for the bits a cartridge leaves floating); `peek`: without effects. */
    bool (*io_read)(struct C64Cart *cart, uint16_t address, EmuTime now, bool peek,
                    uint8_t *value);
    void (*io_write)(struct C64Cart *cart, uint16_t address, uint8_t value, EmuTime now);
    /* Where the type asks: ROML or ROMH NULL, an Ultimax hole (false: open bus). */
    bool (*read)(struct C64Cart *cart, uint16_t address, EmuTime now, bool peek,
                 uint8_t *value);
    void (*write)(struct C64Cart *cart, uint16_t address, uint8_t value);
    /* The freeze button (NULL: none); false if it does nothing now. Its /NMI falls; held low
     * while cart->nmi (a type's register may pull it too). */
    bool (*freeze)(struct C64Cart *cart);
} C64CartType;

typedef struct C64Cart {
    const C64CartType *type;      /* NULL: no cartridge */
    char     name[33];            /* the CRT's */
    uint16_t version;
    uint8_t  crt_exrom, crt_game; /* the header's lines (0: low) */
    uint8_t  crt_subtype;         /* the header's revision byte (Comal-80's grey board: 1) */
    /* Its ROM by banks: bank b's ROML at rom + b * 16 KB, its ROMH 8 KB after (FFh where the
     * file has none); `present`: bit 0 a ROML, bit 1 a ROMH. */
    uint8_t *rom;
    unsigned banks;
    uint8_t  present[C64_CART_MAX_BANK];
    uint8_t  ram[C64_CART_RAM];
    C64Flash flash[2];            /* EasyFlash's: ROML's chip, ROMH's */
    /* Its state. */
    bool     exrom, game;         /* the lines low (asserted) */
    const uint8_t *roml, *romh;   /* what 8000h and A000h/E000h read; NULL: c64_cart_read */
    bool     roml_writes, romh_writes;   /* writes there come to c64_cart_write too */
    unsigned bank;
    uint8_t  control;             /* the type's register */
    uint8_t  extra;               /* a second one (Retro Replay's DE01h) */
    uint8_t  flags;               /* the type's own (c64_cart_types.c) */
    bool     active;              /* answers its I/O (Action Replay: until told not to) */
    bool     nmi;                 /* holding /NMI low (frozen) */
    EmuTime  off_at;              /* Epyx FastLoad: its capacitor empty from here */
    bool     changed;             /* the map to be made again */
    bool     modified;            /* its flash written since opened or saved */
} C64Cart;

/* A CRT file (`size` bytes) as a cartridge, reset. False with why in `error` (not a CRT, a
 * type not known, a chip it cannot hold). */
bool c64_cart_open(C64Cart *cart, const uint8_t *data, size_t size, CoreError *error);
void c64_cart_close(C64Cart *cart);

/* /RESET at `now`: the type's lines and banks. */
void c64_cart_reset(C64Cart *cart, EmuTime now);

/* The CPU's accesses the machine sends (see above). */
bool c64_cart_io_read(C64Cart *cart, uint16_t address, EmuTime now, bool peek,
                      uint8_t *value);
void c64_cart_io_write(C64Cart *cart, uint16_t address, uint8_t value, EmuTime now);
bool c64_cart_read(C64Cart *cart, uint16_t address, EmuTime now, bool peek, uint8_t *value);
void c64_cart_write(C64Cart *cart, uint16_t address, uint8_t value);

/* The freeze button pressed; false if the cartridge has none. */
bool c64_cart_freeze(C64Cart *cart);

/* The cartridge as a CRT again (its flash as it is now): `*out` (core_free) of `*size`
 * bytes. */
void c64_cart_image(const C64Cart *cart, uint8_t **out, size_t *size);

/* The types (c64_cart_types.c): by the CRT's id (NULL: not known), and by index (NULL past
 * the last). */
const C64CartType *c64_cart_type_find(uint16_t id);
const C64CartType *c64_cart_type_at(unsigned index);

/* ---- For the types (c64_cart_types.c) ---- */

/* Bank `bank`'s ROML and ROMH (wrapped to the banks there are). */
uint8_t *c64_cart_roml(const C64Cart *cart, unsigned bank);
uint8_t *c64_cart_romh(const C64Cart *cart, unsigned bank);

/* The lines (asserted: low) and windows set; the map changed. */
void c64_cart_set(C64Cart *cart, bool exrom, bool game, const uint8_t *roml,
                  const uint8_t *romh);

/* A flash chip of `size` bytes at `data` (8 KB banks `stride` apart): reset; a byte read (its
 * data, or the autoselect's codes) and written (the commands). */
void c64_flash_init(C64Flash *flash, uint8_t *data, uint32_t size, uint32_t stride);
uint8_t c64_flash_read(const C64Flash *flash, uint32_t offset);
/* True when the chip's data changed (a byte programmed, a sector erased). */
bool c64_flash_write(C64Flash *flash, uint32_t offset, uint8_t value);
/* Whether its reads are its data (not autoselect's codes). */
bool c64_flash_reading(const C64Flash *flash);

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_CART_H */
