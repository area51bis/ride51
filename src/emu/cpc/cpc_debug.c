/*
 * emu/cpc/cpc_debug.c - The CPC as a debug target (see cpc_debug.h).
 */
#include "emu/cpc/cpc_debug.h"

#include "core/alloc.h"

struct CpcDebug {
    Z80Debug    z80;          /* first: the target's user */
    CpcMachine *m;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[CPC_REG_COUNT] = {
    Z80_DEBUG_REGISTERS,
    { "RMR", 8, RDP_REG_CONTROL }, { "RAM", 8, RDP_REG_CONTROL }, { "ROM", 8, RDP_REG_CONTROL },
};

static const RdpField FIELDS[] = {
    Z80_DEBUG_FIELDS,
    { "RMR", CPC_REG_RMR, 0, 4, 1 }, { "MODE", CPC_REG_RMR, 0, 2, 1 },
    { "RAM", CPC_REG_RAM, 0, 3, 1 }, { "ROM", CPC_REG_ROM, 0, 8, 1 },
};

/* The 464's four banks, the 6128's eight. */
#define SPACES(banks)                                                                      \
    {                                                                                      \
        { "memory", 0, 16, 0, 0 },                                                         \
        { "io", 0, 16, 0, 0 },                                                             \
        { "bank", 3, 14, 0, banks, 14 },                                                     \
        { "ay", 0, 4, 0, 0 },                                                              \
        { "crtc", 0, 5, 0, 0 },                                                            \
        { "ink", 0, 5, 0, 0 },                                                             \
    }

static const RdpSpace SPACES_64K[] = SPACES(4);
static const RdpSpace SPACES_128K[] = SPACES(8);

#define DESCRIBE(spaces)                                                                   \
    {                                                                                      \
        "cpc", "z80", Z80_DEBUG_CAN,                                                       \
        REGISTERS, CPC_REG_COUNT,                                                          \
        z80_debug_flags, (unsigned)CORE_ARRAY_COUNT(z80_debug_flags),                      \
        spaces, (unsigned)CORE_ARRAY_COUNT(spaces),                                        \
        FIELDS, (unsigned)CORE_ARRAY_COUNT(FIELDS),                                        \
        z80_debug_views, (unsigned)CORE_ARRAY_COUNT(z80_debug_views),                      \
        z80_debug_pointers, (unsigned)CORE_ARRAY_COUNT(z80_debug_pointers),                \
    }

static const RdpDescription DESCRIPTION_64K = DESCRIBE(SPACES_64K);
static const RdpDescription DESCRIPTION_128K = DESCRIBE(SPACES_128K);

static const RdpDescription *describe(void *user)
{
    const CpcDebug *d = (const CpcDebug *)user;
    return d->m->model->bank_count > 4 ? &DESCRIPTION_128K : &DESCRIPTION_64K;
}

/* ---- Registers -------------------------------------------------------------- */

static void read_registers(void *user, RdpValue *values)
{
    const CpcMachine *m = ((CpcDebug *)user)->m;
    z80_debug_read_registers(&m->z, values);
    values[CPC_REG_RMR] = rdp_value_of(m->ga.mode_register);
    values[CPC_REG_RAM] = rdp_value_of(m->ram_config);
    values[CPC_REG_ROM] = rdp_value_of(m->upper_rom);
}

static bool write_register(void *user, unsigned index, const RdpValue *v)
{
    CpcMachine *m = ((CpcDebug *)user)->m;
    uint64_t value = rdp_value_u64(v);
    uint8_t paging[3];
    if (index < Z80_DEBUG_REG_COUNT) {
        return z80_debug_write_register(&m->z, index, value);
    }
    if (index >= CPC_REG_COUNT || value > 0xFFu ||
        (index == CPC_REG_RMR && value > 0x0Fu) || (index == CPC_REG_RAM && value > 7u)) {
        return false;
    }
    paging[0] = m->ga.mode_register;
    paging[1] = m->ram_config;
    paging[2] = m->upper_rom;
    paging[index - CPC_REG_RMR] = (uint8_t)value;
    cpc_machine_set_paging(m, paging[0], paging[1], paging[2]);
    return true;
}

/* ---- Memory ------------------------------------------------------------------- */

/* How many units each space has (0: CPC_SPACE_BANK, by segment). */
static uint32_t space_size(const CpcDebug *d, const RdpAddress *at)
{
    switch (at->space) {
    case CPC_SPACE_MEMORY:
    case CPC_SPACE_IO:   return 0x10000u;
    case CPC_SPACE_BANK: return at->segment < d->m->model->bank_count ? CPC_PAGE_SIZE : 0u;
    case CPC_SPACE_AY:   return 16u;
    case CPC_SPACE_CRTC: return CPC_CRTC_REGISTERS;
    case CPC_SPACE_INK:  return CPC_GA_PENS + 1u;
    default:             return 0;
    }
}

static bool in_space(const CpcDebug *d, const RdpAddress *at, uint32_t size)
{
    return at->offset + size <= space_size(d, at);
}

static uint8_t read_byte(CpcDebug *d, const RdpAddress *at, uint32_t i)
{
    CpcMachine *m = d->m;
    uint16_t a = (uint16_t)(at->offset + i);
    switch (at->space) {
    case CPC_SPACE_IO:   return cpc_machine_peek_port(m, a);
    case CPC_SPACE_BANK: return cpc_machine_bank(m, at->segment)[a];
    case CPC_SPACE_AY:   return ay_reg(&m->ay, a);
    case CPC_SPACE_CRTC: return m->crtc.regs[a];
    case CPC_SPACE_INK:  return m->ga.ink[a];
    default:             return cpc_machine_peek(m, a);
    }
}

static bool read_memory(void *user, const RdpAddress *at, uint8_t *out, uint32_t size)
{
    CpcDebug *d = (CpcDebug *)user;
    uint32_t i;
    if (!in_space(d, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        out[i] = read_byte(d, at, i);
    }
    return true;
}

/* The CRTC's register `r` written as an OUT to it would, the register
 * selected kept. */
static void write_crtc(CpcCrtc *c, unsigned r, uint8_t value)
{
    uint8_t selected = c->selected;
    cpc_crtc_select(c, (uint8_t)r);
    cpc_crtc_write(c, value);
    c->selected = selected;
}

static bool write_memory(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size)
{
    CpcDebug *d = (CpcDebug *)user;
    CpcMachine *m = d->m;
    uint32_t i;
    if (!in_space(d, at, size)) {
        return false;
    }
    for (i = 0; i < size; i++) {
        uint16_t a = (uint16_t)(at->offset + i);
        switch (at->space) {
        case CPC_SPACE_IO:   cpc_machine_out(m, a, data[i]); break;
        case CPC_SPACE_BANK: cpc_machine_bank(m, at->segment)[a] = data[i]; break;
        case CPC_SPACE_AY:   ay_set_reg(&m->ay, cpc_machine_now(m), a, data[i]); break;
        case CPC_SPACE_CRTC: write_crtc(&m->crtc, a, data[i]); break;
        case CPC_SPACE_INK:  m->ga.ink[a] = (uint8_t)(data[i] & 0x1Fu); break;
        default:             cpc_machine_poke(m, a, data[i]); break;
        }
    }
    return true;
}

/* Between what the CPU sees and the banks: a RAM address (not under a ROM
 * enabled) is in the bank paged there; a bank's byte is where that bank is
 * paged in, if it is. */
static bool translate(void *user, const RdpAddress *from, unsigned space, RdpAddress *out)
{
    const CpcMachine *m = ((CpcDebug *)user)->m;
    unsigned page;
    *out = *from;
    if (space == from->space) {
        return true;
    }
    if (from->space == CPC_SPACE_MEMORY && space == CPC_SPACE_BANK && from->offset <= 0xFFFFu &&
        !cpc_machine_page_rom(m, (unsigned)(from->offset >> 14))) {
        out->space = CPC_SPACE_BANK;
        out->segment = m->bank_at[from->offset >> 14];
        out->offset = from->offset & (CPC_PAGE_SIZE - 1u);
        return true;
    }
    if (from->space == CPC_SPACE_BANK && space == CPC_SPACE_MEMORY) {
        for (page = 0; page < 4; page++) {
            if (!cpc_machine_page_rom(m, page) && m->bank_at[page] == from->segment) {
                out->space = CPC_SPACE_MEMORY;
                out->segment = 0;
                out->offset = (page << 14) | (from->offset & (CPC_PAGE_SIZE - 1u));
                return true;
            }
        }
    }
    return false;
}

/* ---- The machine for the common part --------------------------------------------- */

static uint8_t op_peek(void *machine, uint16_t address)
{
    return cpc_machine_peek((const CpcMachine *)machine, address);
}

static void op_set_breakpoint(void *machine, uint16_t address, bool on)
{
    cpc_machine_set_breakpoint((CpcMachine *)machine, address, on);
}

static void op_set_watches(void *machine, const EmuWatch *list, unsigned count)
{
    cpc_machine_set_watches((CpcMachine *)machine, list, count);
}

static RdpStop op_execute(void *machine, bool one, RdpStopInfo *info)
{
    CpcMachine *m = (CpcMachine *)machine;
    EmuTime span = one ? 1u : CPC_CPU_HZ / 1000u;
    unsigned watch;
    switch (cpc_machine_run(m, cpc_machine_now(m) + span)) {
    case CPC_STOP_BREAK:
        return RDP_STOP_BREAK;
    case CPC_STOP_WATCH:
        if (!cpc_machine_watch_hit(m, &watch)) {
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

CpcDebug *cpc_debug_create(CpcMachine *m)
{
    CpcDebug *d = CORE_NEW(CpcDebug);
    RdpTarget *t = &d->z80.base.target;
    d->m = m;
    z80_debug_init(&d->z80, &m->z, &OPS, m);
    d->z80.base.banks.space = CPC_SPACE_BANK;
    d->z80.base.banks.count = m->model->bank_count;
    d->z80.base.banks.size = CPC_PAGE_SIZE;
    t->describe = describe;
    t->read_registers = read_registers;
    t->write_register = write_register;
    t->read_memory = read_memory;
    t->write_memory = write_memory;
    t->translate = translate;
    return d;
}

void cpc_debug_destroy(CpcDebug *d)
{
    if (d == NULL) {
        return;
    }
    cpu_debug_fini(&d->z80.base);
    core_free(d);
}

const RdpTarget *cpc_debug_target(CpcDebug *d)
{
    return &d->z80.base.target;
}
