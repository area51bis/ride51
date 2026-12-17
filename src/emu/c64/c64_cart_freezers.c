/*
 * emu/c64/c64_cart_freezers.c - The freezers and utilities among the cartridges' kinds (see
 * c64_cart.h): Action Replay and its kin, Retro Replay, the Final Cartridges, KCS, Super
 * Snapshot. Their freeze buttons pull /NMI; most hold it until their register lets go.
 */
#include "emu/c64/c64_cart_internal.h"

/* ---- Action Replay (4.2-6) and Atomic Power: 32 KB in four 8 KB banks, 8 KB of RAM ----
 * DE00h: bits 0-1 the mode, 3-4 the bank, 5 the RAM at 8000h and DF00h, 6 the freeze
 * released, 2 the register gone until /RESET. DF00h: the bank's (or the RAM's) last page.
 * Atomic Power: 22h with bit 5 is 16 KB, its RAM at A000h. */
enum { AR_OFF = 0x04, AR_RAM = 0x20, AR_RELEASE = 0x40, AP_RAM_A000 = 0x01 };

static void ar_apply(C64Cart *c, uint8_t value, bool atomic)
{
    unsigned mode = value & 3u, bank = (value >> 3) & 3u;
    const uint8_t *rom = c64_cart_roml(c, bank);
    bool ram = (value & AR_RAM) != 0;
    c->flags = 0;
    if (atomic && (value & 0xE7u) == 0x22u) {
        mode = M_16K;
        ram = false;
        c->flags = AP_RAM_A000;
    } else if ((value & 0x23u) == 0x22u) {
        mode = M_8K;                              /* RAM and ROM both: 8 KB */
    }
    c->control = (uint8_t)(ram ? value | AR_RAM : value & ~AR_RAM);
    c->bank = bank;
    c->roml_writes = ram;
    c->romh_writes = c->flags != 0;
    c64_cart_mode(c, mode, ram ? c->ram : rom, c->flags != 0 ? c->ram : rom);
}

static void ar_reset(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    ar_apply(c, 0, false);
}

static void ar_store(C64Cart *c, uint16_t address, uint8_t value, bool atomic)
{
    if (!c->active) {
        return;
    }
    if (c64_cart_io2(address)) {
        if ((c->control & AR_RAM) != 0 || c->flags != 0) {
            c->ram[0x1F00u | (address & PAGE)] = value;
        }
        return;
    }
    if ((value & (AR_RELEASE | AR_OFF)) != 0) {
        c->nmi = false;
    }
    ar_apply(c, value, atomic);
    c->active = (value & AR_OFF) == 0;
}

static void ar_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    ar_store(c, address, value, false);
}

static void ap_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    ar_store(c, address, value, true);
}

static bool ar_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    bool ram = (c->control & AR_RAM) != 0 || c->flags != 0;
    CORE_UNUSED(now);
    CORE_UNUSED(peek);
    if (!c->active || !c64_cart_io2(address)) {
        return false;
    }
    *value = (ram ? c->ram : c64_cart_roml(c, c->bank))[0x1F00u | (address & PAGE)];
    return true;
}

static void ar_write(C64Cart *c, uint16_t address, uint8_t value)
{
    c->ram[address & (C64_CART_BANK - 1u)] = value;   /* only where its RAM is */
}

static bool ar_freeze(C64Cart *c)
{
    c->active = true;
    c->nmi = true;
    ar_apply(c, (uint8_t)((unsigned)M_ULTIMAX | AR_RAM | (c->bank << 3)), false);
    return true;
}

/* ---- Action Replay 4: 32 KB, no RAM; DE00h bit 1 /GAME high, 3 /EXROM low, 0 and 4 the
 * bank, 2 the register gone; DF00h the bank's last page; it starts at bank 1 ---- */

static void ar4_apply(C64Cart *c, uint8_t value)
{
    unsigned mode = ((value & 0x02u) ? 0u : 1u) | ((value & 0x08u) ? 0u : 2u);
    c->control = value;
    c64_cart_bank8(c, mode, (value & 1u) | ((value >> 3) & 2u));
}

static void ar4_reset(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    ar4_apply(c, 0x0Bu);                          /* 8 KB, bank 1 */
}

static void ar4_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (c->active && !c64_cart_io2(address)) {
        c->nmi = false;
        ar4_apply(c, value);
        c->active = (value & AR_OFF) == 0;
    }
}

/* DF00h: the bank's last page while the register is there (Action Replay 3 and 4). */
static bool ar34_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    CORE_UNUSED(now);
    CORE_UNUSED(peek);
    if (!c->active || !c64_cart_io2(address)) {
        return false;
    }
    *value = c64_cart_roml(c, c->bank)[0x1F00u | (address & PAGE)];
    return true;
}

/* Ultimax with the bank there (Action Replay 3 and 4), /NMI held until DE00h is written. */
static bool ar34_freeze(C64Cart *c)
{
    c->active = true;
    c->nmi = true;
    c64_cart_bank8(c, M_ULTIMAX, c->bank);
    return true;
}

/* ---- Action Replay 3: 16 KB in two banks; DE00h bit 3 /EXROM low, 0 the bank, 2 the
 * register gone; /GAME never low but frozen; it starts at bank 1 ---- */

static void ar3_apply(C64Cart *c, uint8_t value)
{
    c->control = value;
    c64_cart_bank8(c, (value & 0x08u) ? M_8K : M_OFF, value & 1u);
}

static void ar3_reset(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    ar3_apply(c, 0x09u);
}

static void ar3_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (c->active && !c64_cart_io2(address)) {
        c->nmi = false;
        ar3_apply(c, value);
        c->active = (value & AR_OFF) == 0;
    }
}

/* ---- Retro Replay: 8 KB banks (bits 3, 4, 7 of DE00h), 32 KB of RAM; DE00h bits 0-1 the
 * mode (Ultimax kept while frozen), 5 the RAM, 6 the freeze released, 2 the registers gone;
 * DE01h (its first write) AllowBank, NoFreeze and the REU's map, the bank on each; both read
 * back as the status ---- */
enum { RR_FROZEN = 0x01, RR_ALLOW_BANK = 0x02, RR_NO_FREEZE = 0x04, RR_REU = 0x08,
       RR_WRITTEN = 0x10 };

static uint8_t *rr_ram(C64Cart *c)
{
    return c->ram + ((c->flags & RR_ALLOW_BANK) != 0 ? (c->bank & 3u) * C64_CART_BANK : 0u);
}

static void rr_apply(C64Cart *c)
{
    bool ram = (c->control & AR_RAM) != 0;
    unsigned mode = (c->flags & RR_FROZEN) != 0 ? M_ULTIMAX : c->control & 3u;
    const uint8_t *rom = c64_cart_roml(c, c->bank);
    c->roml_writes = ram;
    c64_cart_mode(c, mode, ram ? rr_ram(c) : rom, rom);
}

static void rr_reset(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    rr_apply(c);
}

static void rr_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (!c->active) {
        return;
    }
    if (c64_cart_io2(address)) {
        if ((c->control & AR_RAM) != 0 && (c->flags & RR_REU) == 0) {
            rr_ram(c)[0x1F00u | (address & PAGE)] = value;
        }
        return;
    }
    if ((address & 0xFFu) > 1u) {
        return;
    }
    c->bank = ((value >> 3) & 3u) | ((value >> 5) & 4u);
    if ((address & 0xFFu) == 1u) {
        if ((c->flags & RR_WRITTEN) == 0) {
            c->flags = (uint8_t)(c->flags | RR_WRITTEN | ((value & 0x02u) ? RR_ALLOW_BANK : 0)
                                 | ((value & 0x04u) ? RR_NO_FREEZE : 0)
                                 | ((value & 0x40u) ? RR_REU : 0));
        }
        rr_apply(c);
        return;
    }
    if ((value & AR_RELEASE) != 0) {
        c->flags &= (uint8_t)~RR_FROZEN;
        c->nmi = false;
    }
    c->control = value;
    rr_apply(c);
    c->active = (value & AR_OFF) == 0;
}

static bool rr_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    unsigned mode = (c->flags & RR_FROZEN) != 0 ? M_ULTIMAX : c->control & 3u;
    CORE_UNUSED(now);
    CORE_UNUSED(peek);
    if (!c->active) {
        return false;
    }
    if (!c64_cart_io2(address)) {
        if ((address & 0xFFu) < 2u) {             /* the status */
            *value = (uint8_t)(((c->flags & RR_ALLOW_BANK) ? 0x02u : 0)
                               | ((c->flags & RR_FROZEN) ? 0x04u : 0)
                               | ((c->bank & 3u) << 3) | ((c->bank & 4u) << 5)
                               | ((c->flags & RR_REU) ? 0x40u : 0));
            return true;
        }
        if ((c->flags & RR_REU) != 0) {           /* the REU's map: 9E02h-9EFFh here */
            *value = c->roml[0x1E00u | (address & PAGE)];
            return true;
        }
        return false;
    }
    if ((c->flags & RR_REU) != 0) {
        return false;                             /* DF00h left to an REU */
    }
    if ((c->control & AR_RAM) != 0 && (c->flags & RR_FROZEN) == 0) {
        *value = rr_ram(c)[0x1F00u | (address & PAGE)];
        return true;
    }
    if (mode == M_ULTIMAX || mode == M_16K) {
        return false;
    }
    *value = c64_cart_roml(c, c->bank)[0x1F00u | (address & PAGE)];
    return true;
}

static void rr_write(C64Cart *c, uint16_t address, uint8_t value)
{
    rr_ram(c)[address & (C64_CART_BANK - 1u)] = value;
}

static bool rr_freeze(C64Cart *c)
{
    if ((c->flags & RR_NO_FREEZE) != 0) {
        return false;
    }
    c->active = true;
    c->nmi = true;
    c->flags |= RR_FROZEN;
    rr_apply(c);
    return true;
}

/* ---- Final Cartridge III: 16 KB banks; DFFFh bits 0-1 (0-3) the bank, 4 /EXROM, 5 /GAME
 * (0: low), 6 /NMI (0: pulled), 7 the register hidden; DE00h-DFFFh ROML's last pages ---- */

static void fc3_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    unsigned mode = ((value & 0x10u) ? 2u : 0u) | ((value & 0x20u) ? 0u : 1u);
    CORE_UNUSED(now);
    if (address != 0xDFFFu || !c->active) {
        return;
    }
    c->active = (value & 0x80u) == 0;
    c->nmi = (value & 0x40u) == 0;
    c64_cart_bank16(c, mode, value & 0x0Fu);
}

static bool fc3_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    CORE_UNUSED(now);
    CORE_UNUSED(peek);
    return c64_cart_last_pages(c, address, value);
}

static bool fc3_freeze(C64Cart *c)
{
    c->active = true;
    c->nmi = true;
    c64_cart_bank16(c, M_ULTIMAX, c->bank);
    return true;
}

/* ---- Final Cartridge I: 16 KB; I/O 1 switches it off, I/O 2 on; both show ROML's last
 * pages ---- */

static void fc1_switch(C64Cart *c, uint16_t address)
{
    c->nmi = false;
    c64_cart_bank16(c, c64_cart_io2(address) ? M_16K : M_OFF, 0);
}

static bool fc1_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    CORE_UNUSED(now);
    if (!peek) {
        fc1_switch(c, address);
    }
    return c64_cart_last_pages(c, address, value);
}

static void fc1_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(value);
    CORE_UNUSED(now);
    fc1_switch(c, address);
}

static bool ultimax_freeze(C64Cart *c)
{
    c64_cart_bank16(c, M_ULTIMAX, c->bank);
    return true;
}

/* ---- KCS Power Cartridge: 16 KB; DE00h's address bit 1 sets the mode (reads: off or 8 KB,
 * writes: Ultimax or 16 KB), DE00h-DEFFh ROML's next to last page; 128 bytes of RAM at
 * DF00h, DF80h-DFFFh the lines' status ---- */

static bool kcs_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    CORE_UNUSED(now);
    if (!c64_cart_io2(address)) {
        if (!peek) {
            c64_cart_bank16(c, (address & 2u) ? M_OFF : M_8K, 0);
        }
        *value = c64_cart_roml(c, 0)[LAST_PAGES | (address & PAGE)];
    } else if ((address & 0x80u) != 0) {
        *value = (uint8_t)((*value & 0x3Fu) | (c->exrom ? 0 : 0x80u) | (c->game ? 0 : 0x40u));
    } else {
        *value = c->ram[address & 0x7Fu];
    }
    return true;
}

static void kcs_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (!c64_cart_io2(address)) {
        c64_cart_bank16(c, (address & 2u) ? M_ULTIMAX : M_16K, 0);
    } else if ((address & 0x80u) == 0) {
        c->ram[address & 0x7Fu] = value;
    }
}

/* ---- Super Snapshot V5: 16 KB banks, 32 KB of RAM (8 KB seen); DE00h bit 0 /GAME high and
 * the freeze released, 1 /EXROM low with ROM (else its RAM at 8000h), 2 and 4 (5) the bank,
 * 3 the ROM and register gone; DE00h-DEFFh ROML's next to last page ---- */
enum { SS_ROM_OFF = 0x01 };

static void ss5_apply(C64Cart *c, uint8_t value)
{
    unsigned mode = ((value & 1u) ? 0u : 1u) | ((value & 2u) ? 0u : 2u);
    unsigned bank = ((value >> 2) & 1u) | ((value >> 3) & 2u) | (c->banks > 4u ? (value >> 3)
                                                                                    & 4u : 0u);
    bool ram = (value & 2u) == 0;
    if ((value & 1u) != 0) {
        c->nmi = false;
    }
    c->control = value;
    c->bank = bank;
    c->roml_writes = ram;
    c64_cart_mode(c, mode, ram ? c->ram : c64_cart_roml(c, bank), c64_cart_romh(c, bank));
    if ((value & 0x08u) != 0) {
        c->flags |= SS_ROM_OFF;
    }
}

static void ss5_reset(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    ss5_apply(c, 0);                              /* Ultimax, its RAM at 8000h: it starts */
}

static void ss5_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (!c64_cart_io2(address) && (c->flags & SS_ROM_OFF) == 0) {
        ss5_apply(c, value);
    }
}

static bool ss5_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    CORE_UNUSED(now);
    CORE_UNUSED(peek);
    if (c64_cart_io2(address) || (c->flags & SS_ROM_OFF) != 0) {
        return false;
    }
    *value = c64_cart_roml(c, c->bank)[LAST_PAGES | (address & PAGE)];
    return true;
}

static void ss5_write(C64Cart *c, uint16_t address, uint8_t value)
{
    c->ram[address & (C64_CART_BANK - 1u)] = value;
}

static bool ss5_freeze(C64Cart *c)
{
    c->flags &= (uint8_t)~SS_ROM_OFF;
    ss5_apply(c, (uint8_t)(c->control & 0x34u));       /* Ultimax, its RAM, the bank kept */
    c->nmi = true;
    return true;
}

/* ---- The rows ---- */

const C64CartType C64_CART_FREEZERS[] = {
    { 1, "Action Replay", 0, false, ar_reset, ar_io_read, ar_io_write, NULL, ar_write,
      ar_freeze },
    { 2, "KCS Power Cartridge", 0, false, c64_cart_reset_16k, kcs_io_read, kcs_io_write, NULL, NULL,
      ultimax_freeze },
    { 3, "Final Cartridge III", 0, false, c64_cart_reset_16k, fc3_io_read, fc3_io_write, NULL, NULL,
      fc3_freeze },
    { 9, "Atomic Power", 0, false, ar_reset, ar_io_read, ap_io_write, NULL, ar_write,
      ar_freeze },
    { 13, "Final Cartridge I", 0, false, c64_cart_reset_16k, fc1_io_read, fc1_io_write, NULL, NULL,
      ultimax_freeze },
    { 20, "Super Snapshot V5", 0, false, ss5_reset, ss5_io_read, ss5_io_write, NULL,
      ss5_write, ss5_freeze },
    { 30, "Action Replay 4", 0, false, ar4_reset, ar34_io_read, ar4_io_write, NULL, NULL,
      ar34_freeze },
    { 35, "Action Replay 3", 0, false, ar3_reset, ar34_io_read, ar3_io_write, NULL, NULL,
      ar34_freeze },
    { 36, "Retro Replay", 0, false, rr_reset, rr_io_read, rr_io_write, NULL, rr_write,
      rr_freeze },
};

const unsigned C64_CART_FREEZER_COUNT = CORE_ARRAY_COUNT(C64_CART_FREEZERS);
