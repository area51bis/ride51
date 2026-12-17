/*
 * emu/nes/nes_debug.c - The NES as a debug target (see nes_debug.h).
 */
#include "emu/nes/nes_debug.h"

#include "core/alloc.h"
#include "rdp/rdp_translate.h"

#define RAM_END    0x2000u     /* 0000h-1FFFh: the RAM four times */
#define RAM_BITS   11u         /* its 2 KB */
#define SRAM_START 0x6000u
#define PRG_START  0x8000u
#define PRG_BITS   13u         /* the mapper's 8 KB slots */
#define PRG_SLOT   (1u << PRG_BITS)
#define CHR_PAGE   0x400u
#define PPU_REGS   0x2000u
#define IO_REGS    0x4000u

struct NesDebug {
    M6502Debug  m6502;        /* first: the target's user */
    NesMachine *m;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[NES_REG_COUNT] = {
    M6502_DEBUG_REGISTERS,
    { "PPUCTRL", 8, RDP_REG_CONTROL }, { "PPUMASK", 8, RDP_REG_CONTROL },
    { "PPUSTATUS", 8, RDP_REG_CONTROL }, { "OAMADDR", 8, RDP_REG_CONTROL },
    { "V", 16, RDP_REG_CONTROL },      { "T", 16, RDP_REG_CONTROL },
    { "FX", 3, RDP_REG_CONTROL },      { "W", 1, RDP_REG_CONTROL },
    { "PRG0", 16, RDP_REG_CONTROL },   { "PRG1", 16, RDP_REG_CONTROL },
    { "PRG2", 16, RDP_REG_CONTROL },   { "PRG3", 16, RDP_REG_CONTROL },
    { "CHR0", 16, RDP_REG_CONTROL },   { "CHR1", 16, RDP_REG_CONTROL },
    { "CHR2", 16, RDP_REG_CONTROL },   { "CHR3", 16, RDP_REG_CONTROL },
    { "CHR4", 16, RDP_REG_CONTROL },   { "CHR5", 16, RDP_REG_CONTROL },
    { "CHR6", 16, RDP_REG_CONTROL },   { "CHR7", 16, RDP_REG_CONTROL },
    { "CYCLE", 64, RDP_REG_CONTROL },  { "FRAME", 64, RDP_REG_CONTROL },
    { "LINE", 16, RDP_REG_CONTROL },   { "DOT", 16, RDP_REG_CONTROL },
};

/* The 6502's, the PPU's registers whole and their bits (as NESdev names them), the PPU's
 * scroll registers, the banks and the counters. */
static const RdpField FIELDS[] = {
    M6502_DEBUG_FIELDS,
    { "PPUCTRL", NES_REG_PPUCTRL, 0, 8, 1 },
    { "NMI", NES_REG_PPUCTRL, 7, 1, 1 },  { "H", NES_REG_PPUCTRL, 5, 1, 1 },
    { "BG", NES_REG_PPUCTRL, 4, 1, 1 },   { "SPR", NES_REG_PPUCTRL, 3, 1, 1 },
    { "INC", NES_REG_PPUCTRL, 2, 1, 1 },  { "NT", NES_REG_PPUCTRL, 0, 2, 1 },
    { "PPUMASK", NES_REG_PPUMASK, 0, 8, 1 },
    { "b", NES_REG_PPUMASK, 4, 1, 1 },    { "s", NES_REG_PPUMASK, 3, 1, 1 },
    { "Gr", NES_REG_PPUMASK, 0, 1, 1 },   { "EMPH", NES_REG_PPUMASK, 5, 3, 1 },
    { "PPUSTATUS", NES_REG_PPUSTATUS, 0, 8, 1 },
    { "VBL", NES_REG_PPUSTATUS, 7, 1, 1 }, { "HIT", NES_REG_PPUSTATUS, 6, 1, 1 },
    { "OVF", NES_REG_PPUSTATUS, 5, 1, 1 },
    { "OAMADDR", NES_REG_OAMADDR, 0, 8, 1 },
    { "V", NES_REG_V, 0, 16, 1 },         { "T", NES_REG_T, 0, 16, 1 },
    { "FX", NES_REG_FX, 0, 3, 1 },        { "W", NES_REG_W, 0, 1, 1 },
    { "PRG0", NES_REG_PRG0, 0, 16, 1 },   { "PRG1", NES_REG_PRG0 + 1, 0, 16, 1 },
    { "PRG2", NES_REG_PRG0 + 2, 0, 16, 1 }, { "PRG3", NES_REG_PRG0 + 3, 0, 16, 1 },
    { "CHR0", NES_REG_CHR0, 0, 16, 1 },   { "CHR1", NES_REG_CHR0 + 1, 0, 16, 1 },
    { "CHR2", NES_REG_CHR0 + 2, 0, 16, 1 }, { "CHR3", NES_REG_CHR0 + 3, 0, 16, 1 },
    { "CHR4", NES_REG_CHR0 + 4, 0, 16, 1 }, { "CHR5", NES_REG_CHR0 + 5, 0, 16, 1 },
    { "CHR6", NES_REG_CHR0 + 6, 0, 16, 1 }, { "CHR7", NES_REG_CHR0 + 7, 0, 16, 1 },
    { "CYCLE", NES_REG_CYCLE, 0, 64, 1 }, { "FRAME", NES_REG_FRAME, 0, 64, 1 },
    { "LINE", NES_REG_LINE, 0, 16, 1 },   { "DOT", NES_REG_DOT, 0, 16, 1 },
};

static const RdpSpace SPACES[] = {
    { "memory", 0, 16, 0, 0 }, { "ram", 0, 11, 0, 0 }, { "prg", 0, 23, 0, 0, 13 },
    { "chr", 0, 21, 0, 0 },    { "sram", 0, 20, 0, 0 }, { "vram", 0, 14, 0, 0 },
    { "oam", 0, 8, 0, 0 },     { "io", 0, 5, 0, 0 },
};

static const RdpDescription DESCRIPTION = {
    "nes", "6502", M6502_DEBUG_CAN,
    REGISTERS, NES_REG_COUNT,
    m6502_debug_flags, (unsigned)CORE_ARRAY_COUNT(m6502_debug_flags),
    SPACES, (unsigned)CORE_ARRAY_COUNT(SPACES),
    FIELDS, (unsigned)CORE_ARRAY_COUNT(FIELDS),
    m6502_debug_views, (unsigned)CORE_ARRAY_COUNT(m6502_debug_views),
    m6502_debug_pointers, (unsigned)CORE_ARRAY_COUNT(m6502_debug_pointers),
};

/* ---- Registers -------------------------------------------------------------- */

/* The PPU's registers written as the CPU writes them: each one's address (0: read only),
 * from PPUCTRL on. */
static const uint16_t PPU_WRITTEN[] = { PPU_REGS, PPU_REGS + 1u, 0u, PPU_REGS + 3u };

static void read_registers(void *user, RdpValue *values)
{
    const NesMachine *m = ((NesDebug *)user)->m;
    const NesPpu *p = &m->ppu;
    bool cart = m->cart.prg != NULL;
    unsigned i;
    m6502_debug_read_registers(&m->cpu, values);
    values[NES_REG_PPUCTRL] = rdp_value_of(p->ctrl);
    values[NES_REG_PPUMASK] = rdp_value_of(p->mask);
    values[NES_REG_PPUSTATUS] = rdp_value_of(nes_ppu_peek(p, 2u) & 0xE0u);
    values[NES_REG_OAMADDR] = rdp_value_of(p->oam_addr);
    values[NES_REG_V] = rdp_value_of(p->v);
    values[NES_REG_T] = rdp_value_of(p->t);
    values[NES_REG_FX] = rdp_value_of(p->x);
    values[NES_REG_W] = rdp_value_of(p->w);
    for (i = 0; i < 4; i++) {
        values[NES_REG_PRG0 + i] = rdp_value_of(cart ? m->cart.prg_bank[i] / PRG_SLOT : 0u);
    }
    for (i = 0; i < 8; i++) {
        uint32_t at = cart && m->cart.chr_latched ? (uint32_t)(p->chr[i] - m->cart.chr)
                                                   : m->cart.chr_bank[i];   /* the latch's */
        values[NES_REG_CHR0 + i] = rdp_value_of(cart ? at / CHR_PAGE : 0u);
    }
    values[NES_REG_CYCLE] = rdp_value_of(nes_machine_cycle(m));
    values[NES_REG_FRAME] = rdp_value_of(p->frame);
    values[NES_REG_LINE] = rdp_value_of(p->line);
    values[NES_REG_DOT] = rdp_value_of(p->dot);
}

static bool write_register(void *user, unsigned index, const RdpValue *v)
{
    NesMachine *m = ((NesDebug *)user)->m;
    uint64_t value = rdp_value_u64(v);
    unsigned ppu = index - NES_REG_PPUCTRL;
    if (index < M6502_DEBUG_REG_COUNT) {
        return m6502_debug_write_register(&m->cpu, index, value);
    }
    if (ppu >= CORE_ARRAY_COUNT(PPU_WRITTEN) || PPU_WRITTEN[ppu] == 0u || value > 0xFFu) {
        return false;
    }
    nes_machine_write(m, PPU_WRITTEN[ppu], (uint8_t)value);
    return true;
}

/* ---- Memory ------------------------------------------------------------------- */

/* Each space's size. */
static uint32_t space_size(const NesMachine *m, unsigned space)
{
    const NesCart *c = &m->cart;
    bool cart = c->prg != NULL;
    switch (space) {
    case NES_SPACE_MEMORY: return 0x10000u;
    case NES_SPACE_RAM:    return NES_RAM_SIZE;
    case NES_SPACE_PRG:    return cart ? c->prg_mask + 1u : 0u;
    case NES_SPACE_CHR:    return cart ? c->chr_mask + 1u : 0u;
    case NES_SPACE_SRAM:   return cart && c->ram != NULL ? c->ram_mask + 1u : 0u;
    case NES_SPACE_VRAM:   return 0x4000u;
    case NES_SPACE_OAM:    return sizeof m->ppu.oam;
    case NES_SPACE_IO:     return NES_IO_REGS;
    default:               return 0u;
    }
}

static bool in_space(const NesMachine *m, const RdpAddress *at, uint32_t size)
{
    return at->segment == 0 && at->offset + size <= space_size(m, at->space);
}

static uint8_t read_byte(const NesMachine *m, unsigned space, uint32_t a)
{
    switch (space) {
    case NES_SPACE_RAM:  return m->ram[a];
    case NES_SPACE_PRG:  return m->cart.prg[a];
    case NES_SPACE_CHR:  return m->cart.chr[a];
    case NES_SPACE_SRAM: return m->cart.ram[a];
    case NES_SPACE_VRAM: return nes_ppu_peek_memory(&m->ppu, (uint16_t)a);
    case NES_SPACE_OAM:  return m->ppu.oam[a];
    case NES_SPACE_IO:   return m->io_written[a];
    default:             return nes_machine_peek(m, (uint16_t)a);
    }
}

static bool read_memory(void *user, const RdpAddress *at, uint8_t *out, uint32_t size)
{
    const NesMachine *m = ((NesDebug *)user)->m;
    uint32_t i;
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        out[i] = read_byte(m, at->space, (uint32_t)(at->offset + i));
    }
    return true;
}

static void write_byte(NesMachine *m, unsigned space, uint32_t a, uint8_t value)
{
    switch (space) {
    case NES_SPACE_RAM:  m->ram[a] = value; break;
    case NES_SPACE_PRG:  m->cart.prg[a] = value; break;
    case NES_SPACE_CHR:  m->cart.chr[a] = value; break;
    case NES_SPACE_SRAM: m->cart.ram[a] = value; break;
    case NES_SPACE_VRAM: nes_ppu_poke_memory(&m->ppu, (uint16_t)a, value); break;
    case NES_SPACE_OAM:  nes_ppu_poke_oam(&m->ppu, (uint8_t)a, value); break;
    case NES_SPACE_IO:   nes_machine_write(m, (uint16_t)(IO_REGS + a), value); break;
    default:             nes_machine_poke(m, (uint16_t)a, value); break;
    }
}

static bool write_memory(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size)
{
    NesMachine *m = ((NesDebug *)user)->m;
    uint32_t i;
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        write_byte(m, at->space, (uint32_t)(at->offset + i), data[i]);
    }
    return true;
}

/* ---- Translation ---------------------------------------------------------------- */

/* Between what the CPU sees and the RAM, the PRG ROM and the cartridge's RAM, as they are
 * paged now (rdp_translate: the CPU's address `a` there). */
static bool memory_to_ram(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    (void)space;
    CORE_UNUSED(machine);
    *out = a & (NES_RAM_SIZE - 1u);
    return a < RAM_END;
}

/* The 8 KB slot of `a` (8000h-FFFFh): its offset there, whether it shows the cartridge's RAM
 * (the FDS's). */
static uint32_t slot_offset(const NesMachine *m, uint32_t a)
{
    return m->cart.prg_bank[((a - PRG_START) / PRG_SLOT) & 3u] + (a & (PRG_SLOT - 1u));
}

static bool ram_slot(const NesMachine *m, uint32_t a)
{
    return (m->cart.prg_ram >> (((a - PRG_START) / PRG_SLOT) & 3u)) & 1u;
}

/* 6000h-7FFFh showing the PRG ROM (the FME-7's). */
static bool low_rom(const NesMachine *m, uint32_t a)
{
    return m->cart.low_rom && a >= SRAM_START && a < PRG_START;
}

static bool memory_to_prg(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    (void)space;
    const NesMachine *m = (const NesMachine *)machine;
    bool low = low_rom(m, a);
    *out = low ? (m->cart.low_bank + (a - SRAM_START)) & m->cart.prg_mask : slot_offset(m, a);
    return m->cart.prg != NULL && (low || (a >= PRG_START && !ram_slot(m, a)));
}

static bool memory_to_sram(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    (void)space;
    const NesMachine *m = (const NesMachine *)machine;
    bool high = a >= PRG_START;
    *out = high ? slot_offset(m, a) : (m->cart.low_bank + (a - SRAM_START)) & m->cart.ram_mask;
    return m->cart.prg != NULL && m->cart.ram != NULL && m->cart.ram_on && a >= SRAM_START &&
           !low_rom(m, a) && (!high || ram_slot(m, a));
}

static const RdpTranslation TRANSLATIONS[] = {
    { NES_SPACE_RAM, RAM_BITS, memory_to_ram },
    { NES_SPACE_PRG, PRG_BITS, memory_to_prg },
    { NES_SPACE_SRAM, PRG_BITS, memory_to_sram },
};

static bool translate(void *user, const RdpAddress *from, unsigned space, RdpAddress *out)
{
    return rdp_translate_by(TRANSLATIONS, (unsigned)CORE_ARRAY_COUNT(TRANSLATIONS),
                            ((NesDebug *)user)->m, from, space, out);
}

/* ---- The machine for the common part --------------------------------------------- */

static uint8_t op_peek(void *machine, uint32_t address)
{
    return nes_machine_peek((const NesMachine *)machine, (uint16_t)address);
}

static void op_set_breakpoint(void *machine, uint32_t address, bool on)
{
    nes_machine_set_breakpoint((NesMachine *)machine, (uint16_t)address, on);
}

static void op_set_watches(void *machine, const EmuWatch *list, unsigned count)
{
    nes_machine_set_watches((NesMachine *)machine, list, count);
}

static EmuStop op_run(void *machine, EmuTime until)
{
    return nes_machine_run((NesMachine *)machine, until);
}

static EmuTime op_now(const void *machine)
{
    return nes_machine_now((const NesMachine *)machine);
}

static EmuTime op_per_second(const void *machine)
{
    return ((const NesMachine *)machine)->model->master_hz;
}

static bool op_watch_hit(const void *machine, unsigned *watch)
{
    return nes_machine_watch_hit((const NesMachine *)machine, watch);
}

static const CpuDebugOps OPS = {
    op_peek, op_set_breakpoint, op_set_watches, op_run, op_now, op_per_second, op_watch_hit,
    NULL
};

/* ---- Object ------------------------------------------------------------------- */

NesDebug *nes_debug_create(NesMachine *m)
{
    NesDebug *d = CORE_NEW(NesDebug);
    RdpTarget *t = &d->m6502.base.target;
    d->m = m;
    m6502_debug_init(&d->m6502, &m->cpu, &OPS, m);
    d->m6502.base.banks.space = NES_SPACE_RAM;
    d->m6502.base.banks.count = 1;
    d->m6502.base.banks.size = NES_RAM_SIZE;
    d->m6502.base.description = &DESCRIPTION;
    t->read_registers = read_registers;
    t->write_register = write_register;
    t->read_memory = read_memory;
    t->write_memory = write_memory;
    t->translate = translate;
    return d;
}

void nes_debug_destroy(NesDebug *d)
{
    if (d == NULL) {
        return;
    }
    cpu_debug_fini(&d->m6502.base);
    core_free(d);
}

const RdpTarget *nes_debug_target(NesDebug *d)
{
    return &d->m6502.base.target;
}
