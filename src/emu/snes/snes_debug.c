/*
 * emu/snes/snes_debug.c - The SNES as a debug target (see snes_debug.h).
 */
#include "emu/snes/snes_debug.h"

#include "core/alloc.h"
#include "rdp/rdp_translate.h"

#define CPU_SIZE    0x1000000u
#define PAGE_SHIFT  W65816_PAGE_SHIFT
#define PAGE_MASK   W65816_PAGE_MASK
#define ROM_WINDOW  15u          /* the ROM seen in 32 KB windows (LoROM's; HiROM's halves) */
#define SRAM_WINDOW 12u          /* the cartridge's RAM: the CPU's pages */
#define WRAM_WINDOW 13u          /* the work RAM: its 8 KB in the system banks */
#define DOT_CYCLES  4u           /* master cycles a dot */
#define CGRAM_SIZE  0x200u
#define APU_SIZE    0x10000u

struct SnesDebug {
    W65816Debug  w65816;      /* first: the target's user */
    SnesMachine *m;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[SNES_REG_COUNT] = {
    W65816_DEBUG_REGISTERS,
    { "INIDISP", 8, RDP_REG_CONTROL }, { "BGMODE", 8, RDP_REG_CONTROL },
    { "TM", 8, RDP_REG_CONTROL },      { "NMITIMEN", 8, RDP_REG_CONTROL },
    { "HDMAEN", 8, RDP_REG_CONTROL },  { "CYCLE", 64, RDP_REG_CONTROL },
    { "FRAME", 64, RDP_REG_CONTROL },  { "LINE", 16, RDP_REG_CONTROL },
    { "DOT", 16, RDP_REG_CONTROL },
};

/* The 65816's, the registers whole and their bits (as the SNES's manuals name them), the
 * counters. */
static const RdpField FIELDS[] = {
    W65816_DEBUG_FIELDS,
    { "INIDISP", SNES_REG_INIDISP, 0, 8, 1 },
    { "BLANK", SNES_REG_INIDISP, 7, 1, 1 }, { "BRIGHT", SNES_REG_INIDISP, 0, 4, 1 },
    { "BGMODE", SNES_REG_BGMODE, 0, 8, 1 },
    { "MODE", SNES_REG_BGMODE, 0, 3, 1 },   { "BG3PRI", SNES_REG_BGMODE, 3, 1, 1 },
    { "TM", SNES_REG_TM, 0, 8, 1 },
    { "NMITIMEN", SNES_REG_NMITIMEN, 0, 8, 1 },
    { "NMI", SNES_REG_NMITIMEN, 7, 1, 1 },  { "IRQ", SNES_REG_NMITIMEN, 4, 2, 1 },
    { "JOY", SNES_REG_NMITIMEN, 0, 1, 1 },
    { "HDMAEN", SNES_REG_HDMAEN, 0, 8, 1 },
    { "CYCLE", SNES_REG_CYCLE, 0, 64, 1 },  { "FRAME", SNES_REG_FRAME, 0, 64, 1 },
    { "LINE", SNES_REG_LINE, 0, 16, 1 },    { "DOT", SNES_REG_DOT, 0, 16, 1 },
};

static const RdpSpace SPACES[] = {
    { "memory", 0, 24, 0, 0 },  { "wram", 0, 17, 0, 0, WRAM_WINDOW },
    { "rom", 0, 24, 0, 0, ROM_WINDOW }, { "sram", 0, 20, 0, 0, SRAM_WINDOW },
    { "vram", 0, 16, 0, 0 },    { "cgram", 0, 9, 0, 0 },
    { "oam", 0, 10, 0, 0 },     { "aram", 0, 16, 0, 0 },
};

static const RdpDescription DESCRIPTION = {
    "snes", "65816", W65816_DEBUG_CAN,
    REGISTERS, SNES_REG_COUNT,
    w65816_debug_flags, (unsigned)CORE_ARRAY_COUNT(w65816_debug_flags),
    SPACES, (unsigned)CORE_ARRAY_COUNT(SPACES),
    FIELDS, (unsigned)CORE_ARRAY_COUNT(FIELDS),
    w65816_debug_views, (unsigned)CORE_ARRAY_COUNT(w65816_debug_views),
    w65816_debug_pointers, (unsigned)CORE_ARRAY_COUNT(w65816_debug_pointers),
};

/* ---- Registers -------------------------------------------------------------- */

/* The registers after the 65816's that are written as the CPU writes them: their
 * addresses. */
static const uint16_t WRITTEN[] = { 0x2100u, 0x2105u, 0x212Cu, 0x4200u, 0x420Cu };

static void read_registers(void *user, RdpValue *values)
{
    const SnesMachine *m = ((SnesDebug *)user)->m;
    EmuTime now = snes_machine_now(m);
    unsigned v, h;
    w65816_debug_read_registers(&m->cpu, values);
    snes_machine_position(m, now, &v, &h);
    values[SNES_REG_INIDISP] = rdp_value_of(m->ppu.inidisp);
    values[SNES_REG_BGMODE] = rdp_value_of(m->ppu.bgmode);
    values[SNES_REG_TM] = rdp_value_of(m->ppu.tm);
    values[SNES_REG_NMITIMEN] = rdp_value_of(m->nmitimen);
    values[SNES_REG_HDMAEN] = rdp_value_of(m->hdmaen);
    values[SNES_REG_CYCLE] = rdp_value_of(now);
    values[SNES_REG_FRAME] = rdp_value_of(m->frames);
    values[SNES_REG_LINE] = rdp_value_of(v);
    values[SNES_REG_DOT] = rdp_value_of(h / DOT_CYCLES);
}

static bool write_register(void *user, unsigned index, const RdpValue *v)
{
    SnesMachine *m = ((SnesDebug *)user)->m;
    uint64_t value = rdp_value_u64(v);
    unsigned written = index - SNES_REG_INIDISP;
    if (index < W65816_DEBUG_REG_COUNT) {
        return w65816_debug_write_register(&m->cpu, index, value);
    }
    if (written >= CORE_ARRAY_COUNT(WRITTEN) || value > 0xFFu) {
        return false;
    }
    snes_machine_write(m, WRITTEN[written], (uint8_t)value);
    return true;
}

/* ---- Memory ------------------------------------------------------------------- */

static uint32_t space_size(const SnesMachine *m, unsigned space)
{
    switch (space) {
    case SNES_SPACE_MEMORY: return CPU_SIZE;
    case SNES_SPACE_WRAM:   return SNES_WRAM_SIZE;
    case SNES_SPACE_ROM:    return m->cart.rom != NULL ? m->cart.rom_size : 0u;
    case SNES_SPACE_SRAM:   return m->cart.sram != NULL ? m->cart.sram_size : 0u;
    case SNES_SPACE_VRAM:   return SNES_VRAM_SIZE;
    case SNES_SPACE_CGRAM:  return CGRAM_SIZE;
    case SNES_SPACE_OAM:    return SNES_OAM_SIZE;
    case SNES_SPACE_ARAM:   return APU_SIZE;
    default:                return 0u;
    }
}

static bool in_space(const SnesMachine *m, const RdpAddress *at, uint32_t size)
{
    return at->segment == 0 && at->offset + size <= space_size(m, at->space);
}

static uint8_t read_byte(const SnesMachine *m, unsigned space, uint32_t a)
{
    switch (space) {
    case SNES_SPACE_WRAM:  return m->wram[a];
    case SNES_SPACE_ROM:   return m->cart.rom[a];
    case SNES_SPACE_SRAM:  return m->cart.sram[a];
    case SNES_SPACE_VRAM:  return m->ppu.vram[a];
    case SNES_SPACE_CGRAM: return (uint8_t)(m->ppu.cgram[a >> 1] >> ((a & 1u) * 8u));
    case SNES_SPACE_OAM:   return m->ppu.oam[a];
    case SNES_SPACE_ARAM:  return m->apu.ram[a];
    default:               return snes_machine_peek(m, a);
    }
}

static bool read_memory(void *user, const RdpAddress *at, uint8_t *out, uint32_t size)
{
    const SnesMachine *m = ((SnesDebug *)user)->m;
    uint32_t i;
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        out[i] = read_byte(m, at->space, (uint32_t)(at->offset + i));
    }
    return true;
}

static void write_byte(SnesMachine *m, unsigned space, uint32_t a, uint8_t value)
{
    uint16_t *color = &m->ppu.cgram[(a >> 1) & 0xFFu];
    switch (space) {
    case SNES_SPACE_WRAM:  m->wram[a] = value; break;
    case SNES_SPACE_ROM:   m->cart.rom[a] = value; break;
    case SNES_SPACE_SRAM:  m->cart.sram[a] = value; break;
    case SNES_SPACE_VRAM:  m->ppu.vram[a] = value; break;
    case SNES_SPACE_CGRAM:   /* 15 bits */
        *color = (uint16_t)((a & 1u) ? ((*color & 0x00FFu) | (value & 0x7Fu) << 8)
                                     : ((*color & 0xFF00u) | value));
        break;
    case SNES_SPACE_OAM:   m->ppu.oam[a] = value; break;
    case SNES_SPACE_ARAM:  m->apu.ram[a] = value; break;
    default:               snes_machine_poke(m, a, value); break;
    }
}

static bool write_memory(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size)
{
    SnesMachine *m = ((SnesDebug *)user)->m;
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

/* Between what the CPU sees and the work RAM, the ROM and the cartridge's RAM, as the
 * cartridge maps them now (the CPU's pages: a coprocessor's banks too). */
/* Whether the CPU's page of `a` shows `base`'s `size` bytes: `a`'s offset there. */
static bool page_in(const SnesMachine *m, uint32_t a, const uint8_t *base, uint32_t size,
                    uint32_t *out)
{
    uintptr_t page = (uintptr_t)m->page_read[a >> PAGE_SHIFT], start = (uintptr_t)base;
    *out = (uint32_t)(page - start) + (a & PAGE_MASK);
    return page != 0 && base != NULL && page - start < size;
}

static bool memory_to_wram(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    (void)space;
    const SnesMachine *m = (const SnesMachine *)machine;
    return page_in(m, a, m->wram, SNES_WRAM_SIZE, out);
}

/* A page of the CPU's inside `base`'s `size` bytes, or an address the cartridge decodes to
 * `area` (the pages through the bus: the ROM lent, a small RAM). */
static bool in_cart(const SnesMachine *m, uint32_t a, const uint8_t *base, uint32_t size,
                    SnesCartArea area, uint32_t *out)
{
    if (m->page_read[a >> PAGE_SHIFT] != NULL) {
        return page_in(m, a, base, size, out);
    }
    return base != NULL && snes_cart_decode(&m->cart, a, out) == area;
}

static bool memory_to_rom(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    (void)space;
    const SnesMachine *m = (const SnesMachine *)machine;
    return in_cart(m, a, m->cart.rom, m->cart.rom_size, SNES_CART_ROM, out);
}

static bool memory_to_sram(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    (void)space;
    const SnesMachine *m = (const SnesMachine *)machine;
    return in_cart(m, a, m->cart.sram, m->cart.sram_size, SNES_CART_SRAM, out);
}

static const RdpTranslation TRANSLATIONS[] = {
    { SNES_SPACE_WRAM, WRAM_WINDOW, memory_to_wram },
    { SNES_SPACE_ROM, ROM_WINDOW, memory_to_rom },
    { SNES_SPACE_SRAM, SRAM_WINDOW, memory_to_sram },
};

static bool translate(void *user, const RdpAddress *from, unsigned space, RdpAddress *out)
{
    return rdp_translate_in(TRANSLATIONS, (unsigned)CORE_ARRAY_COUNT(TRANSLATIONS),
                            ((SnesDebug *)user)->m, CPU_SIZE, from, space, out);
}

/* ---- The machine for the common part --------------------------------------------- */

static uint8_t op_peek(void *machine, uint32_t address)
{
    return snes_machine_peek((const SnesMachine *)machine, address);
}

static void op_set_breakpoint(void *machine, uint32_t address, bool on)
{
    snes_machine_set_breakpoint((SnesMachine *)machine, address, on);
}

static void op_set_watches(void *machine, const EmuWatch *list, unsigned count)
{
    snes_machine_set_watches((SnesMachine *)machine, list, count);
}

static EmuStop op_run(void *machine, EmuTime until)
{
    return snes_machine_run((SnesMachine *)machine, until);
}

static EmuTime op_now(const void *machine)
{
    return snes_machine_now((const SnesMachine *)machine);
}

static EmuTime op_per_second(const void *machine)
{
    return ((const SnesMachine *)machine)->model->master_hz;
}

static bool op_watch_hit(const void *machine, unsigned *watch)
{
    return snes_machine_watch_hit((const SnesMachine *)machine, watch);
}

static const CpuDebugOps OPS = {
    op_peek, op_set_breakpoint, op_set_watches, op_run, op_now, op_per_second, op_watch_hit,
    NULL
};

/* ---- Object ------------------------------------------------------------------- */

SnesDebug *snes_debug_create(SnesMachine *m)
{
    SnesDebug *d = CORE_NEW(SnesDebug);
    RdpTarget *t = &d->w65816.base.target;
    d->m = m;
    w65816_debug_init(&d->w65816, &m->cpu, &OPS, m);
    d->w65816.base.banks.space = SNES_SPACE_WRAM;
    d->w65816.base.banks.count = 1;
    d->w65816.base.banks.size = SNES_WRAM_SIZE;
    d->w65816.base.description = &DESCRIPTION;
    t->read_registers = read_registers;
    t->write_register = write_register;
    t->read_memory = read_memory;
    t->write_memory = write_memory;
    t->translate = translate;
    return d;
}

void snes_debug_destroy(SnesDebug *d)
{
    if (d == NULL) {
        return;
    }
    cpu_debug_fini(&d->w65816.base);
    core_free(d);
}

const RdpTarget *snes_debug_target(SnesDebug *d)
{
    return &d->w65816.base.target;
}
