/*
 * emu/sms/sms_debug.c - The Master System as a debug target (see sms_debug.h).
 */
#include "emu/sms/sms_debug.h"

#include "core/alloc.h"
#include "rdp/rdp_translate.h"

#define MC_PORT    0x3Eu
#define IOC_PORT   0x3Fu
#define RAM_START  0xC000u
#define RAM_SHIFT  13u         /* the RAM's 8 KB, twice */
#define BANK_SHIFT 14u         /* the mappers' 16 KB banks */
#define PSG_REGS   8u
#define PSG_LATCH  0x80u
#define PSG_VOLUME 1u          /* an odd register: a volume */
#define PSG_NOISE  6u

struct SmsDebug {
    Z80Debug    z80;          /* first: the target's user */
    SmsMachine *m;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[SMS_REG_COUNT] = {
    Z80_DEBUG_REGISTERS,
    { "MC", 8, RDP_REG_CONTROL },    { "IOC", 8, RDP_REG_CONTROL },
    { "VDPS", 8, RDP_REG_CONTROL },  { "BANK0", 8, RDP_REG_CONTROL },
    { "BANK1", 8, RDP_REG_CONTROL }, { "BANK2", 8, RDP_REG_CONTROL },
};

/* The memory control whole and its bits (low: enabled), the I/O control, the status's bits
 * (as SMS Power names them), the banks. */
static const RdpField FIELDS[] = {
    Z80_DEBUG_FIELDS,
    { "MC", SMS_REG_MC, 0, 8, 1 },
    { "EXP", SMS_REG_MC, 7, 1, 1 },    { "CART", SMS_REG_MC, 6, 1, 1 },
    { "CARD", SMS_REG_MC, 5, 1, 1 },   { "RAM", SMS_REG_MC, 4, 1, 1 },
    { "BIOS", SMS_REG_MC, 3, 1, 1 },   { "IO", SMS_REG_MC, 2, 1, 1 },
    { "IOC", SMS_REG_IOC, 0, 8, 1 },
    { "INT", SMS_REG_VDPS, 7, 1, 1 },  { "OVR", SMS_REG_VDPS, 6, 1, 1 },
    { "COL", SMS_REG_VDPS, 5, 1, 1 },
    { "BANK0", SMS_REG_BANK0, 0, 8, 1 }, { "BANK1", SMS_REG_BANK1, 0, 8, 1 },
    { "BANK2", SMS_REG_BANK2, 0, 8, 1 },
};

static const RdpSpace SPACES[] = {
    { "memory", 0, 16, 0, 0 }, { "io", 0, 16, 0, 0 }, { "ram", 0, 13, 0, 0 },
    { "vram", 0, 14, 0, 0 },   { "cram", 0, 6, 0, 0 }, { "vdp", 0, 4, 0, 0 },
    { "psg", 0, 4, 0, 0 },     { "sram", 0, 15, 0, 0 }, { "rom", 0, 22, 0, 0, 14 },
};

static const RdpDescription DESCRIPTION = {
    "sms", "z80", Z80_DEBUG_CAN,
    REGISTERS, SMS_REG_COUNT,
    z80_debug_flags, (unsigned)CORE_ARRAY_COUNT(z80_debug_flags),
    SPACES, (unsigned)CORE_ARRAY_COUNT(SPACES),
    FIELDS, (unsigned)CORE_ARRAY_COUNT(FIELDS),
    z80_debug_views, (unsigned)CORE_ARRAY_COUNT(z80_debug_views),
    z80_debug_pointers, (unsigned)CORE_ARRAY_COUNT(z80_debug_pointers),
};

/* ---- Registers -------------------------------------------------------------- */

static void read_registers(void *user, RdpValue *values)
{
    const SmsMachine *m = ((SmsDebug *)user)->m;
    unsigned i;
    z80_debug_read_registers(&m->z, values);
    values[SMS_REG_MC] = rdp_value_of(m->memory_control);
    values[SMS_REG_IOC] = rdp_value_of(m->io_control);
    values[SMS_REG_VDPS] = rdp_value_of(m->vdp.status);
    for (i = 0; i < 3; i++) {
        values[SMS_REG_BANK0 + i] = rdp_value_of(m->mapped != NULL ? m->mapped->bank[i] : 0u);
    }
}

static bool write_register(void *user, unsigned index, const RdpValue *v)
{
    SmsMachine *m = ((SmsDebug *)user)->m;
    uint64_t value = rdp_value_u64(v);
    if (index < Z80_DEBUG_REG_COUNT) {
        return z80_debug_write_register(&m->z, index, value);
    }
    if (value > 0xFFu || index == SMS_REG_VDPS) {
        return false;
    }
    if (index >= SMS_REG_BANK0) {
        return sms_machine_set_bank(m, index - SMS_REG_BANK0, (uint8_t)value);
    }
    sms_machine_out(m, index == SMS_REG_MC ? MC_PORT : IOC_PORT, (uint8_t)value);
    return true;
}

/* ---- Memory ------------------------------------------------------------------- */

/* The cartridge, while the memory control shows it; else NULL. */
static const SmsCart *cart_shown(const SmsMachine *m)
{
    return m->mapped == &m->media[SMS_CARTRIDGE] ? m->mapped : NULL;
}

/* The cartridge's ROM's bytes (its banks: a power of two), 0 without one. */
static uint32_t rom_size(const SmsMachine *m)
{
    const SmsCart *c = sms_machine_medium(m, SMS_CARTRIDGE);
    return c != NULL ? (c->bank_mask + 1u) * SMS_BANK_SIZE : 0u;
}

static uint32_t sram_size(const SmsMachine *m)
{
    const SmsCart *c = sms_machine_medium(m, SMS_CARTRIDGE);
    return c != NULL ? sms_mappers[c->mapper].ram_size : 0u;
}

/* Each space's size. */
static uint32_t space_size(const SmsMachine *m, unsigned space)
{
    static const uint32_t SIZE[] = { 0x10000u, 0x10000u, 0u, 0x4000u,
                                     0u, 0u, 2u * PSG_REGS, 0u, 0u };
    switch (space) {
    case SMS_SPACE_VDP:  return tms_register_count(&m->vdp);
    case SMS_SPACE_CRAM: return tms_cram_bytes(&m->vdp);
    case SMS_SPACE_SRAM: return sram_size(m);
    case SMS_SPACE_RAM:  return m->ram_mask + 1u;
    case SMS_SPACE_ROM:  return rom_size(m);
    default:             return space < CORE_ARRAY_COUNT(SIZE) ? SIZE[space] : 0u;
    }
}

static bool in_space(const SmsMachine *m, const RdpAddress *at, uint32_t size)
{
    return at->segment == 0 && at->offset + size <= space_size(m, at->space);
}

static uint8_t read_byte(SmsMachine *m, const RdpAddress *at, uint32_t i)
{
    uint32_t a = (uint32_t)(at->offset + i);   /* in_space: in range */
    switch (at->space) {
    case SMS_SPACE_IO:   return sms_machine_peek_port(m, (uint16_t)a);
    case SMS_SPACE_RAM:  return m->ram[a];
    case SMS_SPACE_VRAM: return m->vdp.vram[a];
    case SMS_SPACE_CRAM: return tms_cram_byte(&m->vdp, a);
    case SMS_SPACE_VDP:  return m->vdp.reg[a];
    case SMS_SPACE_PSG:  return (uint8_t)(sn_reg(&m->psg, a >> 1) >> ((a & 1u) * 8u));
    case SMS_SPACE_SRAM: return sms_cart_ram(&m->media[SMS_CARTRIDGE])[a];
    case SMS_SPACE_ROM:  return m->media[SMS_CARTRIDGE].rom[a];
    default:             return sms_machine_peek(m, (uint16_t)a);
    }
}

static bool read_memory(void *user, const RdpAddress *at, uint8_t *out, uint32_t size)
{
    SmsMachine *m = ((SmsDebug *)user)->m;
    uint32_t i;
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        out[i] = read_byte(m, at, i);
    }
    return true;
}

/* A PSG register's byte written as a program would set the register: a latch byte (a tone's
 * low 4 bits, the noise, a volume) and a tone's data byte; the latch the program left kept. */
static void write_psg(SmsMachine *m, uint32_t a, uint8_t byte, EmuTime now)
{
    unsigned reg = a >> 1, shift = (a & 1u) * 8u;
    unsigned value = (sn_reg(&m->psg, reg) & ~(0xFFu << shift)) | (unsigned)byte << shift;
    uint8_t latched = m->psg.latched;
    sn_write(&m->psg, now, (uint8_t)(PSG_LATCH | reg << 4 | (value & 0x0Fu)));
    if (!(reg & PSG_VOLUME) && reg != PSG_NOISE) {
        sn_write(&m->psg, now, (uint8_t)((value >> 4) & 0x3Fu));
    }
    m->psg.latched = latched;
}

static bool write_memory(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size)
{
    SmsMachine *m = ((SmsDebug *)user)->m;
    EmuTime now = sms_machine_now(m);
    uint32_t i;
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        uint32_t a = (uint32_t)(at->offset + i);   /* in_space: in range */
        switch (at->space) {
        case SMS_SPACE_IO:   sms_machine_out(m, (uint16_t)a, data[i]); break;
        case SMS_SPACE_RAM:  m->ram[a] = data[i]; break;
        case SMS_SPACE_VRAM: tms_poke_vram(&m->vdp, a, data[i], now); break;
        case SMS_SPACE_CRAM: tms_poke_cram_byte(&m->vdp, a, data[i], now); break;
        case SMS_SPACE_VDP:  tms_set_register(&m->vdp, a, data[i], now); break;
        case SMS_SPACE_PSG:  write_psg(m, a, data[i], now); break;
        case SMS_SPACE_SRAM: sms_cart_ram(&m->media[SMS_CARTRIDGE])[a] = data[i]; break;
        case SMS_SPACE_ROM:  m->media[SMS_CARTRIDGE].rom[a] = data[i]; break;
        default:             sms_machine_poke(m, (uint16_t)a, data[i]); break;
        }
    }
    return true;
}

#define CV_RAM_START  0x6000u
#define CV_CART_START 0x8000u

/* Between what the CPU sees and the RAM, while it is on: C000h-FFFFh its bytes mirrored (a
 * ColecoVision's 6000h-7FFFh, unless the Super Game Module's RAM is over it). */
static bool memory_to_ram(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    (void)space;
    const SmsMachine *m = (const SmsMachine *)machine;
    *out = a & m->ram_mask;
    if (m->coleco) {
        return !m->sgm_upper && a >= CV_RAM_START && a < CV_CART_START;
    }
    return !(m->memory_control & SMS_MC_RAM) && a >= RAM_START;
}

/* A ColecoVision's cartridge's ROM at 8000h-FFFFh (the MegaCart's last bank, then its
 * chosen one; another's first 32 KB). */
static long coleco_rom_offset(const SmsMachine *m, uint32_t a)
{
    const SmsCart *c = sms_machine_medium(m, SMS_CARTRIDGE);
    unsigned bank = (a >> BANK_SHIFT) - 2u;
    if (c == NULL || a < CV_CART_START) {
        return -1;
    }
    if (c->mapper == SMS_MAPPER_MEGACART) {
        bank = bank == 0 ? c->bank_mask : m->cv_bank;
    }
    return (long)((bank & c->bank_mask) * SMS_BANK_SIZE + (a & (SMS_BANK_SIZE - 1u)));
}

/* The cartridge's ROM, while it is shown: the banks its mapper shows (not where a Game
 * Gear's BIOS is over it). */
static bool memory_to_rom(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    (void)space;
    const SmsMachine *m = (const SmsMachine *)machine;
    const SmsCart *c = a >= m->bios_shown && !m->coleco ? cart_shown(m) : NULL;
    long offset = m->coleco ? coleco_rom_offset(m, a)
                  : c != NULL ? sms_cart_rom_offset(c, (uint16_t)a) : -1;
    *out = (uint32_t)offset;
    return offset >= 0;
}

static const RdpTranslation TRANSLATIONS[] = {
    { SMS_SPACE_RAM, RAM_SHIFT, memory_to_ram },
    { SMS_SPACE_ROM, BANK_SHIFT, memory_to_rom },
};

static bool translate(void *user, const RdpAddress *from, unsigned space, RdpAddress *out)
{
    return rdp_translate_by(TRANSLATIONS, (unsigned)CORE_ARRAY_COUNT(TRANSLATIONS),
                            ((SmsDebug *)user)->m, from, space, out);
}

/* ---- The machine for the common part --------------------------------------------- */

static uint8_t op_peek(void *machine, uint32_t address)
{
    return sms_machine_peek((const SmsMachine *)machine, (uint16_t)address);
}

static void op_set_breakpoint(void *machine, uint32_t address, bool on)
{
    sms_machine_set_breakpoint((SmsMachine *)machine, (uint16_t)address, on);
}

static void op_set_watches(void *machine, const EmuWatch *list, unsigned count)
{
    sms_machine_set_watches((SmsMachine *)machine, list, count);
}

static EmuStop op_run(void *machine, EmuTime until)
{
    return sms_machine_run((SmsMachine *)machine, until);
}

static EmuTime op_now(const void *machine)
{
    return sms_machine_now((const SmsMachine *)machine);
}

static EmuTime op_per_second(const void *machine)
{
    return ((const SmsMachine *)machine)->model->cpu_hz;
}

static bool op_watch_hit(const void *machine, unsigned *watch)
{
    return sms_machine_watch_hit((const SmsMachine *)machine, watch);
}

static const Z80DebugOps OPS = {
    { op_peek, op_set_breakpoint, op_set_watches, op_run, op_now, op_per_second, op_watch_hit,
    NULL }, NULL
};

/* ---- Object ------------------------------------------------------------------- */

SmsDebug *sms_debug_create(SmsMachine *m)
{
    SmsDebug *d = CORE_NEW(SmsDebug);
    RdpTarget *t = &d->z80.base.target;
    d->m = m;
    z80_debug_init(&d->z80, &m->z, &OPS, m);
    d->z80.base.banks.space = SMS_SPACE_RAM;
    d->z80.base.banks.count = 1;
    d->z80.base.banks.size = m->ram_mask + 1u;
    d->z80.base.description = &DESCRIPTION;
    t->read_registers = read_registers;
    t->write_register = write_register;
    t->read_memory = read_memory;
    t->write_memory = write_memory;
    t->translate = translate;
    return d;
}

void sms_debug_destroy(SmsDebug *d)
{
    if (d == NULL) {
        return;
    }
    cpu_debug_fini(&d->z80.base);
    core_free(d);
}

const RdpTarget *sms_debug_target(SmsDebug *d)
{
    return &d->z80.base.target;
}
