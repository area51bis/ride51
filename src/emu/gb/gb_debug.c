/*
 * emu/gb/gb_debug.c - The Game Boy as a debug target (see gb_debug.h).
 */
#include "emu/gb/gb_debug.h"

#include "core/alloc.h"
#include "rdp/rdp_translate.h"

#define ROM_BANK  0x4000u
#define SRAM_BANK 0x2000u
#define WRAM_DMG  0x2000u    /* the work RAM without the Color's banks */

struct GbDebug {
    Sm83Debug  sm83;           /* first: the target's user */
    GbMachine *m;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[GB_REG_COUNT] = {
    SM83_DEBUG_REGISTERS,
    { "LIN", 8, RDP_REG_CONTROL },    { "DOT", 16, RDP_REG_CONTROL },
    { "ROMB", 16, RDP_REG_CONTROL },  { "RAMB", 8, RDP_REG_CONTROL },
    { "VBK", 8, RDP_REG_CONTROL },    { "SVBK", 8, RDP_REG_CONTROL },
    { "CYCLE", 64, RDP_REG_CONTROL }, { "FRAME", 64, RDP_REG_CONTROL },
};

/* The SM83's halves, then the machine's. */
static const RdpField FIELDS[] = {
    SM83_DEBUG_FIELDS,
    { "LIN", GB_REG_LINE, 0, 8, 1 },        { "DOT", GB_REG_DOT, 0, 16, 1 },
    { "ROMB", GB_REG_ROM_BANK, 0, 16, 1 },  { "RAMB", GB_REG_RAM_BANK, 0, 8, 1 },
    { "VBK", GB_REG_VBK, 0, 8, 1 },         { "SVBK", GB_REG_SVBK, 0, 8, 1 },
    { "CYCLE", GB_REG_CYCLE, 0, 64, 1 },    { "FRAME", GB_REG_FRAME, 0, 64, 1 },
};

/* The CPU sees ROM in 16 KB windows, the cartridge's RAM and VRAM in 8 KB ones, the work
 * RAM in 4 KB ones, high RAM at FF80h, the boot ROM at its own addresses. */
static const RdpSpace SPACES[] = {
    { "memory", 0, 16, 0, 0, 0 }, { "rom", 0, 23, 0, 0, 14 },  { "sram", 0, 17, 0, 0, 13 },
    { "vram", 0, 14, 0, 0, 13 },  { "wram", 0, 15, 0, 0, 12 }, { "oam", 0, 8, 0, 0, 0 },
    { "hram", 0, 7, 0, 0, 7 },    { "boot", 0, 12, 0, 0, 12 },
};

static const RdpDescription DESCRIPTION = {
    "gb", "SM83", SM83_DEBUG_CAN,
    REGISTERS, GB_REG_COUNT,
    sm83_debug_flags, (unsigned)CORE_ARRAY_COUNT(sm83_debug_flags),
    SPACES, (unsigned)CORE_ARRAY_COUNT(SPACES),
    FIELDS, (unsigned)CORE_ARRAY_COUNT(FIELDS),
    sm83_debug_views, (unsigned)CORE_ARRAY_COUNT(sm83_debug_views),
    sm83_debug_pointers, (unsigned)CORE_ARRAY_COUNT(sm83_debug_pointers),
};

/* ---- Registers -------------------------------------------------------------- */

static void read_registers(void *user, RdpValue *values)
{
    const GbMachine *m = ((GbDebug *)user)->m;
    EmuTime now = gb_machine_now(m);
    bool on = (m->ppu.reg[GB_LCDC] & GB_LCDC_ON) != 0 && now >= m->ppu.frame_at;
    uint64_t at = on ? (now - m->ppu.frame_at) % GB_FRAME_DOTS : 0u;
    sm83_debug_read_registers(&m->cpu, values);
    values[GB_REG_LINE] = rdp_value_of(at / GB_LINE_DOTS);
    values[GB_REG_DOT] = rdp_value_of(at % GB_LINE_DOTS);
    values[GB_REG_ROM_BANK] = rdp_value_of(m->cart.romx / ROM_BANK);
    values[GB_REG_RAM_BANK] = rdp_value_of(m->cart.ramx / SRAM_BANK);
    values[GB_REG_VBK] = rdp_value_of(m->vbk);
    values[GB_REG_SVBK] = rdp_value_of(m->cgb_mode && (m->svbk & 7u) != 0 ? m->svbk & 7u : 1u);
    values[GB_REG_CYCLE] = rdp_value_of(now);
    values[GB_REG_FRAME] = rdp_value_of(m->ppu.pictures);
}

static bool write_register(void *user, unsigned index, const RdpValue *v)
{
    GbMachine *m = ((GbDebug *)user)->m;
    return index < SM83_DEBUG_REG_COUNT &&
           sm83_debug_write_register(&m->cpu, index, rdp_value_u64(v));
}

/* ---- Memory ------------------------------------------------------------------- */

static uint32_t wram_size(const GbMachine *m)
{
    return m->model->cgb ? GB_WRAM_SIZE : WRAM_DMG;
}

/* Each space's bytes and size (NULL: the CPU's view). */
static uint8_t *space_bytes(GbMachine *m, unsigned space, uint32_t *size)
{
    const GbCart *c = &m->cart;
    bool color = m->model->cgb;
    *size = 0;
    switch (space) {
    case GB_SPACE_ROM:  *size = c->rom != NULL ? c->rom_mask + 1u : 0u;  return c->rom;
    case GB_SPACE_SRAM: *size = c->rom != NULL ? c->ram_size : 0u;       return c->ram;
    case GB_SPACE_VRAM: *size = color ? GB_VRAM_SIZE : GB_VRAM_BANK;     return m->vram;
    case GB_SPACE_WRAM: *size = wram_size(m);                            return m->wram;
    case GB_SPACE_OAM:  *size = GB_OAM_SIZE;                             return m->oam;
    case GB_SPACE_HRAM: *size = GB_HRAM_SIZE;                            return m->hram;
    case GB_SPACE_BOOT: *size = m->boot_on ? m->model->boot_size : 0u;   return m->boot;
    default:            return NULL;
    }
}

static bool in_space(GbMachine *m, const RdpAddress *at, uint32_t size)
{
    uint32_t bytes;
    if (space_bytes(m, at->space, &bytes) == NULL) {
        bytes = at->space == GB_SPACE_MEMORY ? 0x10000u : 0u;
    }
    return at->segment == 0 && at->offset + size <= bytes;
}

static bool read_memory(void *user, const RdpAddress *at, uint8_t *out, uint32_t size)
{
    GbMachine *m = ((GbDebug *)user)->m;
    uint32_t i, bytes_size;
    const uint8_t *bytes = space_bytes(m, at->space, &bytes_size);
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        uint32_t a = (uint32_t)(at->offset + i);   /* in_space: within the space */
        out[i] = bytes != NULL ? bytes[a] : gb_machine_peek(m, (uint16_t)a);
    }
    return true;
}

static bool write_memory(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size)
{
    GbMachine *m = ((GbDebug *)user)->m;
    uint32_t i, bytes_size;
    uint8_t *bytes = space_bytes(m, at->space, &bytes_size);
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        uint32_t a = (uint32_t)(at->offset + i);   /* in_space: within the space */
        if (bytes != NULL) {
            bytes[a] = data[i];
        } else {
            gb_machine_poke(m, (uint16_t)a, data[i]);
        }
    }
    return true;
}

/* ---- Translation ---------------------------------------------------------------- */

/* Where the CPU's address `a` is in space `space` now: the byte behind it within that
 * space's bytes. */
static bool memory_to(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    GbMachine *m = (GbMachine *)machine;
    uint32_t size;
    const uint8_t *bytes = space_bytes(m, space, &size);
    const uint8_t *byte = gb_machine_byte_at(m, (uint16_t)a);
    if (bytes == NULL || byte == NULL || byte < bytes || byte >= bytes + size) {
        return false;
    }
    *out = (uint32_t)(byte - bytes);
    return true;
}

static const RdpTranslation TRANSLATIONS[] = {
    { GB_SPACE_ROM, 14, memory_to },  { GB_SPACE_SRAM, 13, memory_to },
    { GB_SPACE_VRAM, 13, memory_to }, { GB_SPACE_WRAM, 12, memory_to },
    { GB_SPACE_OAM, 8, memory_to },   { GB_SPACE_HRAM, 7, memory_to },
    { GB_SPACE_BOOT, 12, memory_to },
};

static bool translate(void *user, const RdpAddress *from, unsigned space, RdpAddress *out)
{
    return rdp_translate_by(TRANSLATIONS, (unsigned)CORE_ARRAY_COUNT(TRANSLATIONS),
                            ((GbDebug *)user)->m, from, space, out);
}

/* ---- The machine for the common part --------------------------------------------- */

static uint8_t op_peek(void *machine, uint32_t address)
{
    return gb_machine_peek((GbMachine *)machine, (uint16_t)address);
}

static void op_set_breakpoint(void *machine, uint32_t address, bool on)
{
    gb_machine_set_breakpoint((GbMachine *)machine, (uint16_t)address, on);
}

static void op_set_watches(void *machine, const EmuWatch *list, unsigned count)
{
    gb_machine_set_watches((GbMachine *)machine, list, count);
}

static EmuStop op_run(void *machine, EmuTime until)
{
    return gb_machine_run((GbMachine *)machine, until);
}

static EmuTime op_now(const void *machine)
{
    return gb_machine_now((const GbMachine *)machine);
}

static EmuTime op_per_second(const void *machine)
{
    CORE_UNUSED(machine);
    return GB_DOTS_HZ;
}

static bool op_watch_hit(const void *machine, unsigned *watch)
{
    return gb_machine_watch_hit((const GbMachine *)machine, watch);
}

static const CpuDebugOps OPS = {
    op_peek, op_set_breakpoint, op_set_watches, op_run, op_now, op_per_second, op_watch_hit,
    NULL
};

/* ---- Object ------------------------------------------------------------------- */

GbDebug *gb_debug_create(GbMachine *m)
{
    GbDebug *d = CORE_NEW(GbDebug);
    RdpTarget *t = &d->sm83.base.target;
    d->m = m;
    sm83_debug_init(&d->sm83, &m->cpu, &OPS, m);
    d->sm83.base.banks.space = GB_SPACE_WRAM;
    d->sm83.base.banks.count = 1;
    d->sm83.base.banks.size = wram_size(m);
    d->sm83.base.description = &DESCRIPTION;
    t->read_registers = read_registers;
    t->write_register = write_register;
    t->read_memory = read_memory;
    t->write_memory = write_memory;
    t->translate = translate;
    return d;
}

void gb_debug_destroy(GbDebug *d)
{
    if (d == NULL) {
        return;
    }
    cpu_debug_fini(&d->sm83.base);
    core_free(d);
}

const RdpTarget *gb_debug_target(GbDebug *d)
{
    return &d->sm83.base.target;
}
