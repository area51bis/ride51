/*
 * emu/msx/msx_debug.c - The MSX as a debug target (see msx_debug.h).
 */
#include "emu/msx/msx_debug.h"

#include "core/alloc.h"
#include "rdp/rdp_translate.h"

#define SLOT_PORT  0xA8u
#define HALF_SHIFT 13u        /* the slots' 8 KB halves (msx_slot.h) */

struct MsxDebug {
    Z80Debug    z80;          /* first: the target's user */
    MsxMachine *m;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[MSX_REG_COUNT] = {
    Z80_DEBUG_REGISTERS,
    { "SLOT", 8, RDP_REG_CONTROL }, { "VDPS", 8, RDP_REG_CONTROL },
};

static const RdpField FIELDS[] = {
    Z80_DEBUG_FIELDS,
    { "SLOT0", MSX_REG_SLOT, 0, 2, 1 }, { "SLOT1", MSX_REG_SLOT, 2, 2, 1 },
    { "SLOT2", MSX_REG_SLOT, 4, 2, 1 }, { "SLOT3", MSX_REG_SLOT, 6, 2, 1 },
    { "F", MSX_REG_VDPS, 7, 1, 1 },     { "5S", MSX_REG_VDPS, 6, 1, 1 },
    { "C", MSX_REG_VDPS, 5, 1, 1 },
};

static const RdpSpace SPACES[] = {
    { "memory", 0, 16, 0, 0 }, { "io", 0, 16, 0, 0 }, { "ram", 0, 16, 0, 0, 14 },
    { "vram", 0, 14, 0, 0 },   { "vdp", 0, 3, 0, 0 }, { "ay", 0, 4, 0, 0 },
    { "rom", 0, 22, 0, 0, 13 },
};

static const RdpDescription DESCRIPTION = {
    "msx", "z80", Z80_DEBUG_CAN,
    REGISTERS, MSX_REG_COUNT,
    z80_debug_flags, (unsigned)CORE_ARRAY_COUNT(z80_debug_flags),
    SPACES, (unsigned)CORE_ARRAY_COUNT(SPACES),
    FIELDS, (unsigned)CORE_ARRAY_COUNT(FIELDS),
    z80_debug_views, (unsigned)CORE_ARRAY_COUNT(z80_debug_views),
    z80_debug_pointers, (unsigned)CORE_ARRAY_COUNT(z80_debug_pointers),
};

static const RdpDescription *describe(void *user)
{
    (void)user;
    return &DESCRIPTION;
}

/* ---- Registers -------------------------------------------------------------- */

static void read_registers(void *user, RdpValue *values)
{
    const MsxMachine *m = ((MsxDebug *)user)->m;
    z80_debug_read_registers(&m->z, values);
    values[MSX_REG_SLOT] = rdp_value_of(msx_machine_slot_select(m));
    values[MSX_REG_VDPS] = rdp_value_of(m->vdp.status);
}

static bool write_register(void *user, unsigned index, const RdpValue *v)
{
    MsxMachine *m = ((MsxDebug *)user)->m;
    uint64_t value = rdp_value_u64(v);
    if (index < Z80_DEBUG_REG_COUNT) {
        return z80_debug_write_register(&m->z, index, value);
    }
    if (index != MSX_REG_SLOT || value > 0xFFu) {
        return false;
    }
    msx_machine_out(m, SLOT_PORT, (uint8_t)value);
    return true;
}

/* ---- Memory ------------------------------------------------------------------- */

/* The first cartridge slot's, or NULL. */
static const MsxCart *program_cart(const MsxMachine *m)
{
    return msx_machine_cartridge(m, 0);
}

/* Each space's size, the RAM's, VRAM's and the VDP registers' the model's. */
static uint32_t space_size(const MsxMachine *m, unsigned space)
{
    static const uint32_t SIZE[] = { 0x10000u, 0x10000u, 0u, 0u, 0u, 16u };
    switch (space) {
    case MSX_SPACE_ROM:  return program_cart(m) != NULL ? (uint32_t)program_cart(m)->padded : 0u;
    case MSX_SPACE_RAM:  return (uint32_t)m->ram_size;
    case MSX_SPACE_VRAM: return tms_vram_size(&m->vdp);
    case MSX_SPACE_VDP:  return tms_register_count(&m->vdp);
    default:             return space < CORE_ARRAY_COUNT(SIZE) ? SIZE[space] : 0u;
    }
}

static bool in_space(const MsxMachine *m, const RdpAddress *at, uint32_t size)
{
    return at->segment == 0 && at->offset + size <= space_size(m, at->space);
}

static uint8_t read_byte(MsxMachine *m, const RdpAddress *at, uint32_t i)
{
    uint16_t a = (uint16_t)(at->offset + i);
    switch (at->space) {
    case MSX_SPACE_IO:   return msx_machine_peek_port(m, a);
    case MSX_SPACE_RAM:  return m->ram[at->offset + i];
    case MSX_SPACE_ROM:  return m->cart[0].rom[at->offset + i];
    case MSX_SPACE_VRAM: return m->vdp.vram[at->offset + i];
    case MSX_SPACE_VDP:  return m->vdp.reg[a];
    case MSX_SPACE_AY:   return ay_reg(&m->ay, a);
    default:             return msx_machine_peek(m, a);
    }
}

static bool read_memory(void *user, const RdpAddress *at, uint8_t *out, uint32_t size)
{
    MsxMachine *m = ((MsxDebug *)user)->m;
    uint32_t i;
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        out[i] = read_byte(m, at, i);
    }
    return true;
}

static bool write_memory(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size)
{
    MsxMachine *m = ((MsxDebug *)user)->m;
    EmuTime now = msx_machine_now(m);
    uint32_t i;
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        uint32_t offset = (uint32_t)(at->offset + i);   /* in_space: in range */
        uint16_t a = (uint16_t)offset;
        switch (at->space) {
        case MSX_SPACE_IO:   msx_machine_out(m, a, data[i]); break;
        case MSX_SPACE_RAM:  m->ram[offset] = data[i]; break;
        case MSX_SPACE_ROM:  m->cart[0].rom[offset] = data[i]; break;
        case MSX_SPACE_VRAM: tms_poke_vram(&m->vdp, offset, data[i], now); break;
        case MSX_SPACE_VDP:  tms_set_register(&m->vdp, a, data[i], now); break;
        case MSX_SPACE_AY:   ay_set_reg(&m->ay, now, a, data[i]); break;
        default:             msx_machine_poke(m, a, data[i]); break;
        }
    }
    return true;
}

/* Between what the CPU sees and the RAM: where the RAM's slot is selected, a page shows the
 * RAM at its offset there (the MSX1's the CPU's address, the mapper's its segment's). */
static bool memory_to_ram(const void *machine, uint32_t a, uint32_t *out)
{
    const uint32_t *ram_at = ((const MsxMachine *)machine)->watch.ram_at;
    *out = ram_at[a >> Z80_PAGE_SHIFT] + (a & Z80_PAGE_MASK);
    return ram_at[a >> Z80_PAGE_SHIFT] != EMU_NO_RAM;
}

/* The first cartridge slot's ROM, where the CPU sees that slot: the 8 KB its mapper shows. */
static bool memory_to_rom(const void *machine, uint32_t a, uint32_t *out)
{
    const MsxMachine *m = (const MsxMachine *)machine;
    const MsxCart *c = program_cart(m);
    unsigned half = a >> HALF_SHIFT;
    const uint8_t *block;
    if (c == NULL || !msx_machine_sees_cartridge(m, 0, (uint16_t)a)) {
        return false;
    }
    block = c->slot.read[half] + (half & 1u) * MSX_HALF_SIZE;
    if (block < c->rom || block >= c->rom + c->padded) {
        return false;   /* the slot's FFh */
    }
    *out = (uint32_t)(block - c->rom) + (a & (MSX_HALF_SIZE - 1u));
    return true;
}

static const RdpTranslation TRANSLATIONS[] = {
    { MSX_SPACE_RAM, Z80_PAGE_SHIFT, memory_to_ram },
    { MSX_SPACE_ROM, HALF_SHIFT, memory_to_rom },
};

static bool translate(void *user, const RdpAddress *from, unsigned space, RdpAddress *out)
{
    return rdp_translate_by(TRANSLATIONS, (unsigned)CORE_ARRAY_COUNT(TRANSLATIONS),
                            ((MsxDebug *)user)->m, from, space, out);
}

/* ---- The machine for the common part --------------------------------------------- */

static uint8_t op_peek(void *machine, uint16_t address)
{
    return msx_machine_peek((const MsxMachine *)machine, address);
}

static void op_set_breakpoint(void *machine, uint16_t address, bool on)
{
    msx_machine_set_breakpoint((MsxMachine *)machine, address, on);
}

static void op_set_watches(void *machine, const EmuWatch *list, unsigned count)
{
    msx_machine_set_watches((MsxMachine *)machine, list, count);
}

static RdpStop op_execute(void *machine, bool one, RdpStopInfo *info)
{
    MsxMachine *m = (MsxMachine *)machine;
    EmuTime span = one ? 1u : MSX_CPU_HZ / 1000u;
    unsigned watch;
    switch (msx_machine_run(m, msx_machine_now(m) + span)) {
    case MSX_STOP_BREAK:
        return RDP_STOP_BREAK;
    case MSX_STOP_WATCH:
        if (!msx_machine_watch_hit(m, &watch)) {
            return RDP_STOP_NONE;
        }
        info->breakpoint = (int)watch;
        return RDP_STOP_BREAK;
    default:
        return RDP_STOP_NONE;
    }
}

static const Z80DebugOps OPS = {
    { op_peek, op_set_breakpoint, op_set_watches, op_execute }, NULL
};

/* ---- Object ------------------------------------------------------------------- */

MsxDebug *msx_debug_create(MsxMachine *m)
{
    MsxDebug *d = CORE_NEW(MsxDebug);
    RdpTarget *t = &d->z80.base.target;
    d->m = m;
    z80_debug_init(&d->z80, &m->z, &OPS, m);
    d->z80.base.banks.space = MSX_SPACE_RAM;
    d->z80.base.banks.count = 1;
    d->z80.base.banks.size = (uint32_t)m->ram_size;
    t->describe = describe;
    t->read_registers = read_registers;
    t->write_register = write_register;
    t->read_memory = read_memory;
    t->write_memory = write_memory;
    t->translate = translate;
    return d;
}

void msx_debug_destroy(MsxDebug *d)
{
    if (d == NULL) {
        return;
    }
    cpu_debug_fini(&d->z80.base);
    core_free(d);
}

const RdpTarget *msx_debug_target(MsxDebug *d)
{
    return &d->z80.base.target;
}
