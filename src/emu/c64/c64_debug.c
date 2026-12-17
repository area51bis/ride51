/*
 * emu/c64/c64_debug.c - The C64 as a debug target (see c64_debug.h).
 */
#include "emu/c64/c64_debug.h"

#include "core/alloc.h"
#include "rdp/rdp_translate.h"

#define CART_BITS 13u          /* the cartridge's 8 KB windows */

struct C64Debug {
    M6502Debug  m6502;        /* first: the target's user */
    C64Machine *m;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[C64_REG_COUNT] = {
    M6502_DEBUG_REGISTERS,
    { "00", 8, RDP_REG_CONTROL },     { "01", 8, RDP_REG_CONTROL },
    { "LIN", 16, RDP_REG_CONTROL },   { "CYC", 8, RDP_REG_CONTROL },
    { "VBANK", 16, RDP_REG_CONTROL }, { "BANK", 16, RDP_REG_CONTROL },
    { "CYCLE", 64, RDP_REG_CONTROL }, { "FRAME", 64, RDP_REG_CONTROL },
};

/* The 6502's, the port whole and its lines (as the C64's manuals name them), the VIC-II's
 * line and cycle, the banks and the counters. */
static const RdpField FIELDS[] = {
    M6502_DEBUG_FIELDS,
    { "00", C64_REG_PORT_DIR, 0, 8, 1 },  { "01", C64_REG_PORT, 0, 8, 1 },
    { "LORAM", C64_REG_PORT, 0, 1, 1 },   { "HIRAM", C64_REG_PORT, 1, 1, 1 },
    { "CHAREN", C64_REG_PORT, 2, 1, 1 },
    { "LIN", C64_REG_LINE, 0, 16, 1 },    { "CYC", C64_REG_LINE_CYCLE, 0, 8, 1 },
    { "VBANK", C64_REG_VBANK, 0, 16, 1 }, { "BANK", C64_REG_BANK, 0, 16, 1 },
    { "CYCLE", C64_REG_CYCLE, 0, 64, 1 }, { "FRAME", C64_REG_FRAME, 0, 64, 1 },
};

static const RdpSpace SPACES[] = {
    { "memory", 0, 16, 0, 0 }, { "ram", 0, 16, 0, 0 },    { "color", 0, 10, 0, 0 },
    { "basic", 0, 13, 0, 0 },  { "kernal", 0, 13, 0, 0 }, { "chargen", 0, 12, 0, 0 },
    { "cart", 0, 22, 0, 0, CART_BITS },
};

static const RdpDescription DESCRIPTION = {
    "c64", "6510", M6502_DEBUG_CAN,
    REGISTERS, C64_REG_COUNT,
    m6502_debug_flags, (unsigned)CORE_ARRAY_COUNT(m6502_debug_flags),
    SPACES, (unsigned)CORE_ARRAY_COUNT(SPACES),
    FIELDS, (unsigned)CORE_ARRAY_COUNT(FIELDS),
    m6502_debug_views, (unsigned)CORE_ARRAY_COUNT(m6502_debug_views),
    m6502_debug_pointers, (unsigned)CORE_ARRAY_COUNT(m6502_debug_pointers),
};

/* ---- Registers -------------------------------------------------------------- */

static void read_registers(void *user, RdpValue *values)
{
    const C64Machine *m = ((C64Debug *)user)->m;
    m6502_debug_read_registers(&m->cpu, values);
    values[C64_REG_PORT_DIR] = rdp_value_of(c64_machine_peek(m, 0));
    values[C64_REG_PORT] = rdp_value_of(c64_machine_peek(m, 1));
    values[C64_REG_LINE] = rdp_value_of(m->vic.line);
    values[C64_REG_LINE_CYCLE] = rdp_value_of(m->vic.cycle);
    values[C64_REG_VBANK] = rdp_value_of(m->vic.bank);
    values[C64_REG_BANK] = rdp_value_of(m->cart.type != NULL ? m->cart.bank : 0u);
    values[C64_REG_CYCLE] = rdp_value_of(c64_machine_cycle(m));
    values[C64_REG_FRAME] = rdp_value_of(c64_machine_pictures(m));
}

static bool write_register(void *user, unsigned index, const RdpValue *v)
{
    C64Machine *m = ((C64Debug *)user)->m;
    uint64_t value = rdp_value_u64(v);
    if (index < M6502_DEBUG_REG_COUNT) {
        return m6502_debug_write_register(&m->cpu, index, value);
    }
    if ((index != C64_REG_PORT_DIR && index != C64_REG_PORT) || value > 0xFFu) {
        return false;
    }
    c64_machine_poke(m, (uint16_t)(index - C64_REG_PORT_DIR), (uint8_t)value);
    return true;
}

/* ---- Memory ------------------------------------------------------------------- */

/* Each ROM space's bytes and size (NULL: not one). */
static uint8_t *space_bytes(C64Machine *m, unsigned space, uint32_t *size)
{
    switch (space) {
    case C64_SPACE_BASIC:   *size = C64_BASIC_SIZE;   return m->roms.basic;
    case C64_SPACE_KERNAL:  *size = C64_KERNAL_SIZE;  return m->roms.kernal;
    case C64_SPACE_CHARGEN: *size = C64_CHARGEN_SIZE; return m->roms.chargen;
    case C64_SPACE_CART:
        *size = m->cart.type != NULL ? m->cart.banks * 2u * C64_CART_BANK : 0u;
        return m->cart.rom;
    case C64_SPACE_RAM:     *size = C64_RAM_SIZE;     return m->ram;
    default:                *size = 0;                return NULL;
    }
}

static uint32_t space_size(C64Machine *m, unsigned space)
{
    uint32_t size;
    if (space_bytes(m, space, &size) != NULL) {
        return size;
    }
    return space == C64_SPACE_MEMORY ? 0x10000u
           : space == C64_SPACE_COLOR ? (uint32_t)sizeof m->color : 0u;
}

static bool in_space(C64Machine *m, const RdpAddress *at, uint32_t size)
{
    return at->segment == 0 && at->offset + size <= space_size(m, at->space);
}

static bool read_memory(void *user, const RdpAddress *at, uint8_t *out, uint32_t size)
{
    C64Machine *m = ((C64Debug *)user)->m;
    uint32_t i, bytes_size;
    const uint8_t *bytes = space_bytes(m, at->space, &bytes_size);
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        uint32_t a = (uint32_t)(at->offset + i);   /* in_space: within the space */
        out[i] = bytes != NULL                     ? bytes[a]
                 : at->space == C64_SPACE_COLOR    ? m->color[a]
                                                   : c64_machine_peek(m, (uint16_t)a);
    }
    return true;
}

static bool write_memory(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size)
{
    C64Machine *m = ((C64Debug *)user)->m;
    uint32_t i, bytes_size;
    uint8_t *bytes = space_bytes(m, at->space, &bytes_size);
    if (!in_space(m, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        uint32_t a = (uint32_t)(at->offset + i);   /* in_space: within the space */
        if (bytes != NULL) {
            bytes[a] = data[i];
        } else if (at->space == C64_SPACE_COLOR) {
            m->color[a] = (uint8_t)(data[i] & 0x0Fu);
        } else {
            c64_machine_poke(m, (uint16_t)a, data[i]);
        }
    }
    return true;
}

/* ---- Translation ---------------------------------------------------------------- */

/* Where the CPU's address `a` is in space `space` now: the page's side the PLA gives the CPU
 * within that space's bytes (the port's two bytes are not the RAM's). */
static bool memory_to(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    const C64Machine *m = (const C64Machine *)machine;
    unsigned page = a >> M6502_PAGE_SHIFT;
    uint32_t size;
    const uint8_t *bytes = space_bytes((C64Machine *)m, space, &size);
    const uint8_t *side = page == 0 ? m->ram : m->page_read[page];
    if (bytes == NULL || side == NULL || side < bytes || side >= bytes + size
        || (page == 0 && a < 2u)) {
        return false;
    }
    *out = (uint32_t)(side - bytes) + (a & M6502_PAGE_MASK);
    return true;
}

/* The color RAM at D800h-DBFFh while I/O is there. */
static bool memory_to_color(const void *machine, unsigned space, uint32_t a, uint32_t *out)
{
    (void)space;
    *out = a & 0x3FFu;
    return ((const C64Machine *)machine)->io_mapped && a >= 0xD800u && a < 0xDC00u;
}

static const RdpTranslation TRANSLATIONS[] = {
    { C64_SPACE_RAM, M6502_PAGE_SHIFT, memory_to },
    { C64_SPACE_COLOR, 10, memory_to_color },
    { C64_SPACE_BASIC, 13, memory_to },
    { C64_SPACE_KERNAL, 13, memory_to },
    { C64_SPACE_CHARGEN, 12, memory_to },
    { C64_SPACE_CART, CART_BITS, memory_to },
};

static bool translate(void *user, const RdpAddress *from, unsigned space, RdpAddress *out)
{
    return rdp_translate_by(TRANSLATIONS, (unsigned)CORE_ARRAY_COUNT(TRANSLATIONS),
                            ((C64Debug *)user)->m, from, space, out);
}

/* ---- The machine for the common part --------------------------------------------- */

static uint8_t op_peek(void *machine, uint32_t address)
{
    return c64_machine_peek((const C64Machine *)machine, (uint16_t)address);
}

static void op_set_breakpoint(void *machine, uint32_t address, bool on)
{
    c64_machine_set_breakpoint((C64Machine *)machine, (uint16_t)address, on);
}

static void op_set_watches(void *machine, const EmuWatch *list, unsigned count)
{
    c64_machine_set_watches((C64Machine *)machine, list, count);
}

static EmuStop op_run(void *machine, EmuTime until)
{
    return c64_machine_run((C64Machine *)machine, until);
}

static EmuTime op_now(const void *machine)
{
    return c64_machine_now((const C64Machine *)machine);
}

static EmuTime op_per_second(const void *machine)
{
    return ((const C64Machine *)machine)->model->cpu_hz;
}

static bool op_watch_hit(const void *machine, unsigned *watch)
{
    return c64_machine_watch_hit((const C64Machine *)machine, watch);
}

static const CpuDebugOps OPS = {
    op_peek, op_set_breakpoint, op_set_watches, op_run, op_now, op_per_second, op_watch_hit,
    NULL
};

/* ---- Object ------------------------------------------------------------------- */

C64Debug *c64_debug_create(C64Machine *m)
{
    C64Debug *d = CORE_NEW(C64Debug);
    RdpTarget *t = &d->m6502.base.target;
    d->m = m;
    m6502_debug_init(&d->m6502, &m->cpu, &OPS, m);
    d->m6502.base.banks.space = C64_SPACE_RAM;
    d->m6502.base.banks.count = 1;
    d->m6502.base.banks.size = C64_RAM_SIZE;
    d->m6502.base.description = &DESCRIPTION;
    t->read_registers = read_registers;
    t->write_register = write_register;
    t->read_memory = read_memory;
    t->write_memory = write_memory;
    t->translate = translate;
    return d;
}

void c64_debug_destroy(C64Debug *d)
{
    if (d == NULL) {
        return;
    }
    cpu_debug_fini(&d->m6502.base);
    core_free(d);
}

const RdpTarget *c64_debug_target(C64Debug *d)
{
    return &d->m6502.base.target;
}
