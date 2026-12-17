/*
 * emu/atari/atari_debug.c - The Atari 8-bit computers as a debug target (see atari_debug.h).
 */
#include "emu/atari/atari_debug.h"

#include "core/alloc.h"
#include "rdp/rdp_translate.h"

#define CART_BITS 13u          /* the cartridge's 8 KB windows */
#define PORTB     0xD301u

struct AtariDebug {
    M6502Debug    m6502;      /* first: the target's user */
    AtariMachine *m;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[ATARI_REG_COUNT] = {
    M6502_DEBUG_REGISTERS,
    { "PORTB", 8, RDP_REG_CONTROL }, { "LIN", 16, RDP_REG_CONTROL },
    { "CYC", 8, RDP_REG_CONTROL },   { "BANK", 16, RDP_REG_CONTROL },
    { "CYCLE", 64, RDP_REG_CONTROL }, { "FRAME", 64, RDP_REG_CONTROL },
};

/* The 6502's, PORTB, ANTIC's line and cycle, the cartridge's bank and the counters. */
static const RdpField FIELDS[] = {
    M6502_DEBUG_FIELDS,
    { "PORTB", ATARI_REG_PORTB, 0, 8, 1 },
    { "LIN", ATARI_REG_LINE, 0, 16, 1 },    { "CYC", ATARI_REG_LINE_CYCLE, 0, 8, 1 },
    { "BANK", ATARI_REG_BANK, 0, 16, 1 },
    { "CYCLE", ATARI_REG_CYCLE, 0, 64, 1 }, { "FRAME", ATARI_REG_FRAME, 0, 64, 1 },
};

static const RdpSpace SPACES[] = {
    { "memory", 0, 16, 0, 0 }, { "ram", 0, 16, 0, 0 },   { "ext", 0, 16, 0, 0 },
    { "os", 0, 14, 0, 0 },     { "basic", 0, 13, 0, 0 }, { "game", 0, 13, 0, 0 },
    { "cart", 0, 20, 0, 0, CART_BITS },
};

static const RdpDescription DESCRIPTION = {
    "atari", "6502C", M6502_DEBUG_CAN,
    REGISTERS, ATARI_REG_COUNT,
    m6502_debug_flags, (unsigned)CORE_ARRAY_COUNT(m6502_debug_flags),
    SPACES, (unsigned)CORE_ARRAY_COUNT(SPACES),
    FIELDS, (unsigned)CORE_ARRAY_COUNT(FIELDS),
    m6502_debug_views, (unsigned)CORE_ARRAY_COUNT(m6502_debug_views),
    m6502_debug_pointers, (unsigned)CORE_ARRAY_COUNT(m6502_debug_pointers),
};

/* ---- Registers -------------------------------------------------------------- */

static void read_registers(void *user, RdpValue *values)
{
    const AtariMachine *m = ((AtariDebug *)user)->m;
    EmuTime now = atari_machine_now(m);
    m6502_debug_read_registers(&m->cpu, values);
    values[ATARI_REG_PORTB] = rdp_value_of(pia_port_out(&m->pia, PIA_PORT_B));
    values[ATARI_REG_LINE] = rdp_value_of(m->antic.line);
    values[ATARI_REG_LINE_CYCLE] = rdp_value_of(now >= m->antic.line_start
                                                    ? (now - m->antic.line_start)
                                                          % ATARI_LINE_CYCLES
                                                    : 0u);
    values[ATARI_REG_BANK] = rdp_value_of(m->cart.type != NULL ? m->cart.bank : 0u);
    values[ATARI_REG_CYCLE] = rdp_value_of(now);
    values[ATARI_REG_FRAME] = rdp_value_of(m->antic.pictures);
}

static bool write_register(void *user, unsigned index, const RdpValue *v)
{
    AtariMachine *m = ((AtariDebug *)user)->m;
    uint64_t value = rdp_value_u64(v);
    if (index < M6502_DEBUG_REG_COUNT) {
        return m6502_debug_write_register(&m->cpu, index, value);
    }
    if (index != ATARI_REG_PORTB || value > 0xFFu) {
        return false;
    }
    atari_machine_poke(m, PORTB, (uint8_t)value);
    return true;
}

/* ---- Memory ------------------------------------------------------------------- */

/* Each space's bytes and size (NULL: the CPU's view). */
static uint8_t *space_bytes(AtariMachine *m, unsigned space, uint32_t *size)
{
    const AtariModel *model = m->model;
    *size = 0;
    switch (space) {
    case ATARI_SPACE_RAM:   *size = ATARI_RAM_SIZE;                       return m->ram;
    case ATARI_SPACE_EXT:   *size = model->banks * ATARI_BANK_SIZE;       return m->ext;
    case ATARI_SPACE_OS:    *size = ATARI_OS_SIZE;                        return m->roms.os;
    case ATARI_SPACE_BASIC: *size = model->basic ? ATARI_BASIC_SIZE : 0u; return m->roms.basic;
    case ATARI_SPACE_GAME:  *size = model->game ? ATARI_GAME_SIZE : 0u;   return m->roms.game;
    case ATARI_SPACE_CART:
        *size = m->cart.type != NULL ? (uint32_t)m->cart.size : 0u;
        return m->cart.rom;
    default:
        return NULL;
    }
}

static bool in_space(AtariMachine *m, const RdpAddress *at, uint32_t size)
{
    uint32_t bytes;
    if (space_bytes(m, at->space, &bytes) == NULL) {
        bytes = at->space == ATARI_SPACE_MEMORY ? 0x10000u : 0u;
    }
    return at->segment == 0 && at->offset + size <= bytes;
}

static bool read_memory(void *user, const RdpAddress *at, uint8_t *out, uint32_t size)
{
    AtariMachine *m = ((AtariDebug *)user)->m;
    uint32_t i, bytes_size;
    const uint8_t *bytes = space_bytes(m, at->space, &bytes_size);
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        uint32_t a = (uint32_t)(at->offset + i);   /* in_space: within the space */
        out[i] = bytes != NULL ? bytes[a] : atari_machine_peek(m, (uint16_t)a);
    }
    return true;
}

static bool write_memory(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size)
{
    AtariMachine *m = ((AtariDebug *)user)->m;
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
            atari_machine_poke(m, (uint16_t)a, data[i]);
        }
    }
    return true;
}

/* ---- Translation ---------------------------------------------------------------- */

/* Where the CPU's address `a` is in space `space` now: the page the map gives the CPU to
 * read within that space's bytes. */
static bool memory_to(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    const AtariMachine *m = (const AtariMachine *)machine;
    uint32_t size;
    const uint8_t *bytes = space_bytes((AtariMachine *)m, space, &size);
    const uint8_t *page = m->page_read[a >> M6502_PAGE_SHIFT];
    if (bytes == NULL || page == NULL || page < bytes || page >= bytes + size) {
        return false;
    }
    *out = (uint32_t)(page - bytes) + (a & M6502_PAGE_MASK);
    return true;
}

static const RdpTranslation TRANSLATIONS[] = {
    { ATARI_SPACE_RAM, M6502_PAGE_SHIFT, memory_to },
    { ATARI_SPACE_EXT, M6502_PAGE_SHIFT, memory_to },
    { ATARI_SPACE_OS, M6502_PAGE_SHIFT, memory_to },
    { ATARI_SPACE_BASIC, M6502_PAGE_SHIFT, memory_to },
    { ATARI_SPACE_GAME, M6502_PAGE_SHIFT, memory_to },
    { ATARI_SPACE_CART, M6502_PAGE_SHIFT, memory_to },
};

static bool translate(void *user, const RdpAddress *from, unsigned space, RdpAddress *out)
{
    return rdp_translate_by(TRANSLATIONS, (unsigned)CORE_ARRAY_COUNT(TRANSLATIONS),
                            ((AtariDebug *)user)->m, from, space, out);
}

/* ---- The machine for the common part --------------------------------------------- */

static uint8_t op_peek(void *machine, uint32_t address)
{
    return atari_machine_peek((const AtariMachine *)machine, (uint16_t)address);
}

static void op_set_breakpoint(void *machine, uint32_t address, bool on)
{
    atari_machine_set_breakpoint((AtariMachine *)machine, (uint16_t)address, on);
}

static void op_set_watches(void *machine, const EmuWatch *list, unsigned count)
{
    atari_machine_set_watches((AtariMachine *)machine, list, count);
}

static EmuStop op_run(void *machine, EmuTime until)
{
    return atari_machine_run((AtariMachine *)machine, until);
}

static EmuTime op_now(const void *machine)
{
    return atari_machine_now((const AtariMachine *)machine);
}

static EmuTime op_per_second(const void *machine)
{
    return ((const AtariMachine *)machine)->cpu_hz;
}

static bool op_watch_hit(const void *machine, unsigned *watch)
{
    return atari_machine_watch_hit((const AtariMachine *)machine, watch);
}

static const CpuDebugOps OPS = {
    op_peek, op_set_breakpoint, op_set_watches, op_run, op_now, op_per_second, op_watch_hit,
    NULL
};

/* ---- Object ------------------------------------------------------------------- */

AtariDebug *atari_debug_create(AtariMachine *m)
{
    AtariDebug *d = CORE_NEW(AtariDebug);
    RdpTarget *t = &d->m6502.base.target;
    d->m = m;
    m6502_debug_init(&d->m6502, &m->cpu, &OPS, m);
    d->m6502.base.banks.space = ATARI_SPACE_RAM;
    d->m6502.base.banks.count = 1;
    d->m6502.base.banks.size = ATARI_RAM_SIZE;
    d->m6502.base.description = &DESCRIPTION;
    t->read_registers = read_registers;
    t->write_register = write_register;
    t->read_memory = read_memory;
    t->write_memory = write_memory;
    t->translate = translate;
    return d;
}

void atari_debug_destroy(AtariDebug *d)
{
    if (d == NULL) {
        return;
    }
    cpu_debug_fini(&d->m6502.base);
    core_free(d);
}

const RdpTarget *atari_debug_target(AtariDebug *d)
{
    return &d->m6502.base.target;
}
