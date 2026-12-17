/*
 * emu/zx/zx_debug.c - The Spectrum as a debug target (see zx_debug.h).
 */
#include "emu/zx/zx_debug.h"

#include "core/alloc.h"
#include "emu/z80debug/z80_debug.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

struct ZxDebug {
    Z80Debug   z80;           /* first: the target's user */
    ZxMachine *m;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[ZX_REG_COUNT_PLUS2A] = {
    Z80_DEBUG_REGISTERS, { "7FFD", 8, RDP_REG_CONTROL }, { "1FFD", 8, RDP_REG_CONTROL },
};

/* The 128K's and the +2A's last (the 48K has the others). */
static const RdpField FIELDS[] = {
    Z80_DEBUG_FIELDS,
    { "7FFD", ZX_REG_7FFD, 0, 8, 1 },
    { "1FFD", ZX_REG_1FFD, 0, 8, 1 },
};

/* The 48K has the first two; the AY's registers are `ay_bits` long (5
 * with Turbo Sound: the second chip's at 10h-1Fh). */
#define SPACES_WITH_AY(ay_bits)                                                           \
    {                                                                                     \
        { "memory", 0, 16, 0, 0 },                                                        \
        { "io", 0, 16, 0, 0 },                                                            \
        { "bank", 3, 14, 0, 8, 14 },                                                        \
        { "ay", 0, ay_bits, 0, 0 },                                                       \
    }

static const RdpSpace SPACES[] = SPACES_WITH_AY(4);
static const RdpSpace SPACES_TURBO_SOUND[] = SPACES_WITH_AY(5);

#define DESCRIBE(registers, fields, spaces, space_count)                                  \
    {                                                                                     \
        "zx", "z80", Z80_DEBUG_CAN,                                                       \
        REGISTERS, registers,                                                             \
        z80_debug_flags, (unsigned)CORE_ARRAY_COUNT(z80_debug_flags),                     \
        spaces, space_count,                                                              \
        FIELDS, fields,                                                                   \
        z80_debug_views, (unsigned)CORE_ARRAY_COUNT(z80_debug_views),                     \
        z80_debug_pointers, (unsigned)CORE_ARRAY_COUNT(z80_debug_pointers),               \
    }

#define FIELDS_128K ((unsigned)CORE_ARRAY_COUNT(FIELDS) - 1u)

static const RdpDescription DESCRIPTION_48K =
    DESCRIBE(ZX_REG_COUNT, FIELDS_128K - 1u, SPACES, ZX_SPACE_IO + 1u);
static const RdpDescription DESCRIPTION_128K =
    DESCRIBE(ZX_REG_COUNT_128K, FIELDS_128K, SPACES, (unsigned)CORE_ARRAY_COUNT(SPACES));
static const RdpDescription DESCRIPTION_PLUS2A =
    DESCRIBE(ZX_REG_COUNT_PLUS2A, (unsigned)CORE_ARRAY_COUNT(FIELDS), SPACES,
             (unsigned)CORE_ARRAY_COUNT(SPACES));
static const RdpDescription DESCRIPTION_TURBO_SOUND =
    DESCRIBE(ZX_REG_COUNT_128K, FIELDS_128K, SPACES_TURBO_SOUND,
             (unsigned)CORE_ARRAY_COUNT(SPACES_TURBO_SOUND));

/* Whether the machine has paging (its banks, 7FFDh, the AY). */
static bool paged(const ZxDebug *d)
{
    return (d->m->model->devices & ZX_DEVICE_PAGING) != 0;
}

/* Whether it has the +2A's 1FFDh. */
static bool paged_1ffd(const ZxDebug *d)
{
    return (d->m->model->devices & ZX_DEVICE_PAGING_1FFD) != 0;
}

static const RdpDescription *describe(void *user)
{
    const ZxDebug *d = (const ZxDebug *)user;
    return zx_machine_ay_count(d->m) > 1u ? &DESCRIPTION_TURBO_SOUND
           : paged_1ffd(d)                ? &DESCRIPTION_PLUS2A
           : paged(d)                     ? &DESCRIPTION_128K
                                          : &DESCRIPTION_48K;
}

/* ---- Registers and memory ---------------------------------------------------- */

static void read_registers(void *user, RdpValue *values)
{
    ZxDebug *d = (ZxDebug *)user;
    z80_debug_read_registers(&d->m->z, values);
    if (paged(d)) {
        values[ZX_REG_7FFD] = rdp_value_of(d->m->port_7ffd);
    }
    if (paged_1ffd(d)) {
        values[ZX_REG_1FFD] = rdp_value_of(d->m->port_1ffd);
    }
}

static bool write_register(void *user, unsigned index, const RdpValue *v)
{
    ZxDebug *d = (ZxDebug *)user;
    uint64_t value = rdp_value_u64(v);
    if (index == ZX_REG_7FFD && paged(d) && value <= 0xFFu) {
        zx_machine_set_paging(d->m, (uint8_t)value, d->m->port_1ffd);   /* its lock too */
        return true;
    }
    if (index == ZX_REG_1FFD && paged_1ffd(d) && value <= 0xFFu) {
        zx_machine_set_paging(d->m, d->m->port_7ffd, (uint8_t)value);
        return true;
    }
    return z80_debug_write_register(&d->m->z, index, value);
}

/* Whether `size` bytes from `at` are in one of the machine's spaces. */
static bool in_space(const ZxDebug *d, const RdpAddress *at, uint32_t size)
{
    switch (at->space) {
    case ZX_SPACE_MEMORY:
    case ZX_SPACE_IO:   return at->offset + size <= 0x10000u;
    case ZX_SPACE_BANK: return paged(d) && at->segment < d->m->model->bank_count &&
                               at->offset + size <= ZX_PAGE_SIZE;
    case ZX_SPACE_AY:   return at->offset + size <= 16u * zx_machine_ay_count(d->m);
    default:            return false;
    }
}

static uint8_t read_byte(ZxDebug *d, const RdpAddress *at, uint32_t i)
{
    uint16_t a = (uint16_t)(at->offset + i);
    switch (at->space) {
    case ZX_SPACE_IO:   return zx_machine_peek_port(d->m, a);
    case ZX_SPACE_BANK: return zx_machine_bank(d->m, at->segment)[a];
    case ZX_SPACE_AY:   return ay_reg(&d->m->ay[a >> 4], a & 15u);
    default:            return zx_machine_peek(d->m, a);
    }
}

static bool read_memory(void *user, const RdpAddress *at, uint8_t *out, uint32_t size)
{
    ZxDebug *d = (ZxDebug *)user;
    uint32_t i;
    if (!in_space(d, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        out[i] = read_byte(d, at, i);
    }
    return true;
}

/* The ROM is not written (as the CPU cannot); false then. */
static bool write_memory(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size)
{
    ZxDebug *d = (ZxDebug *)user;
    uint32_t i;
    bool all = true;
    if (!in_space(d, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        uint16_t a = (uint16_t)(at->offset + i);
        switch (at->space) {
        case ZX_SPACE_IO:
            zx_machine_out(d->m, a, data[i]);
            break;
        case ZX_SPACE_BANK:
            zx_machine_bank(d->m, at->segment)[a] = data[i];
            d->m->ula.changes++;
            break;
        case ZX_SPACE_AY:
            zx_machine_set_ay_reg(d->m, a >> 4, a & 15u, data[i]);
            break;
        default:
            zx_machine_poke(d->m, a, data[i]);
            all &= zx_machine_peek(d->m, a) == data[i];
            break;
        }
    }
    return all;
}

/* Between what the CPU sees and the banks: a RAM address is in the bank
 * paged there; a bank's byte is where that bank is paged in (on the 128K,
 * bank 5 at 4000h, 2 at 8000h, the chosen one at C000h; on the +2A
 * anywhere with RAM everywhere), if it is. */
static bool translate(void *user, const RdpAddress *from, unsigned space, RdpAddress *out)
{
    ZxDebug *d = (ZxDebug *)user;
    unsigned page;
    *out = *from;
    if (space == from->space) {
        return true;
    }
    if (!paged(d)) {
        return false;
    }
    if (from->space == ZX_SPACE_MEMORY && space == ZX_SPACE_BANK && from->offset <= 0xFFFFu &&
        zx_machine_page_is_ram(d->m, (unsigned)(from->offset >> 14))) {
        out->space = ZX_SPACE_BANK;
        out->segment = d->m->bank_at[from->offset >> 14];
        out->offset = from->offset & (ZX_PAGE_SIZE - 1u);
        return true;
    }
    if (from->space == ZX_SPACE_BANK && space == ZX_SPACE_MEMORY) {
        for (page = 0; page < 4; page++) {
            if (zx_machine_page_is_ram(d->m, page) && d->m->bank_at[page] == from->segment) {
                out->space = ZX_SPACE_MEMORY;
                out->segment = 0;
                out->offset = (page << 14) | (from->offset & (ZX_PAGE_SIZE - 1u));
                return true;
            }
        }
    }
    return false;
}

/* ---- The ROMs' restarts ----------------------------------------------------- */

#define CALC_END        0x38u   /* end-calc */
#define CALC_MOST       512u    /* literals looked through for it */
#define CALC_STK_DATA   0x34u
#define CALC_SERIES     0x80u   /* 80h-9Fh: a series of (op & 1Fh) constants */

/* The bytes of a number in the calculator's short form (stk-data's). */
static unsigned calc_number_length(uint8_t first)
{
    return 1u + ((first & 0x3Fu) == 0 ? 1u : 0u) + (first >> 6) + 1u;
}

/* The bytes of the calculator's literals from `at` up to and including
 * end-calc; 0 if it is not found within CALC_MOST. Jumps' offsets, numbers
 * and series' constants are stepped over. */
static unsigned calc_length(const ZxMachine *m, uint16_t at)
{
    unsigned n = 0;
    while (n < CALC_MOST) {
        uint8_t op = zx_machine_peek(m, (uint16_t)(at + n));
        n++;
        if (op == CALC_END) {
            return n;
        }
        if (op == 0x00 || op == 0x33 || op == 0x35) {          /* jump-true, jump, dec-jr-nz */
            n++;
        } else if (op == CALC_STK_DATA) {
            n += calc_number_length(zx_machine_peek(m, (uint16_t)(at + n)));
        } else if ((op & 0xE0u) == CALC_SERIES) {
            unsigned k;
            for (k = 0; k < (op & 0x1Fu) && n < CALC_MOST; k++) {
                n += calc_number_length(zx_machine_peek(m, (uint16_t)(at + n)));
            }
        }
    }
    return 0;
}

/* An RST into the ROM paged in: where it comes back (length past PC), or
 * false if it never does. */
static bool rom_restart(const ZxMachine *m, uint8_t address, unsigned *length)
{
    unsigned rom = zx_machine_rom_at0(m), calc;
    ZxRomKind kind = rom == ZX_NO_ROM ? ZX_ROM_DOS : (ZxRomKind)m->model->rom_kinds[rom];
    uint16_t pc = m->z.r.pc.w;
    *length = 1;
    if (kind == ZX_ROM_DOS) {
        return true;                    /* a disk system's (or RAM's) come back as calls do */
    }
    if (address == 0x08) {
        return false;                                  /* an error report */
    }
    if (address == 0x28 && kind == ZX_ROM_ZX81) {
        return false;                                  /* the ZX81's calculator: stepped into */
    }
    if (address == 0x28 && kind == ZX_ROM_EDITOR128) {
        *length = 3;                                   /* the ROM 1 routine's word */
    } else if (address == 0x28 && (calc = calc_length(m, (uint16_t)(pc + 1u))) > 0) {
        *length = 1u + calc;
    }
    return true;
}

/* ---- The machine for the common part --------------------------------------------- */

static uint8_t op_peek(void *machine, uint32_t address)
{
    return zx_machine_peek((const ZxMachine *)machine, (uint16_t)address);
}

static void op_set_breakpoint(void *machine, uint32_t address, bool on)
{
    zx_machine_set_breakpoint((ZxMachine *)machine, (uint16_t)address, on);
}

static void op_set_watches(void *machine, const EmuWatch *list, unsigned count)
{
    zx_machine_set_watches((ZxMachine *)machine, list, count);
}

static EmuStop op_run(void *machine, EmuTime until)
{
    return zx_machine_run((ZxMachine *)machine, until);
}

static EmuTime op_now(const void *machine)
{
    return zx_machine_now((const ZxMachine *)machine);
}

static EmuTime op_per_second(const void *machine)
{
    return ((const ZxMachine *)machine)->model->cpu_hz;
}

static bool op_watch_hit(const void *machine, unsigned *watch)
{
    return zx_machine_watch_hit((const ZxMachine *)machine, watch);
}

static bool op_restart(void *machine, uint8_t address, unsigned *length)
{
    return rom_restart((const ZxMachine *)machine, address, length);
}

static const Z80DebugOps OPS = {
    { op_peek, op_set_breakpoint, op_set_watches, op_run, op_now, op_per_second, op_watch_hit,
    NULL }, op_restart
};

/* ---- Object ------------------------------------------------------------------- */

ZxDebug *zx_debug_create(ZxMachine *m)
{
    ZxDebug *d = CORE_NEW(ZxDebug);
    RdpTarget *t = &d->z80.base.target;
    d->m = m;
    z80_debug_init(&d->z80, &m->z, &OPS, m);
    if (paged(d)) {
        d->z80.base.banks.space = ZX_SPACE_BANK;
        d->z80.base.banks.count = m->model->bank_count;
        d->z80.base.banks.size = ZX_PAGE_SIZE;
    }
    t->describe = describe;
    t->read_registers = read_registers;
    t->write_register = write_register;
    t->read_memory = read_memory;
    t->write_memory = write_memory;
    t->translate = translate;
    return d;
}

void zx_debug_destroy(ZxDebug *d)
{
    if (d == NULL) {
        return;
    }
    cpu_debug_fini(&d->z80.base);
    core_free(d);
}

const RdpTarget *zx_debug_target(ZxDebug *d)
{
    return &d->z80.base.target;
}
