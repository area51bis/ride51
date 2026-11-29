/*
 * emu/zx/zx_debug.c - The Spectrum as a debug target (see zx_debug.h).
 */
#include "emu/zx/zx_debug.h"

#include "core/alloc.h"
#include "z80isa/z80isa.h"
#include "rdp/rdp_goals.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

struct ZxDebug {
    ZxMachine *m;
    RdpTarget  target;
    RdpGoals   goals;
    uint16_t  *breaks;        /* the machine's breakpoints this target set */
    unsigned   break_count;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[ZX_REG_COUNT_PLUS2A] = {
    { "AF", 16, RDP_REG_GENERAL },   { "BC", 16, RDP_REG_GENERAL },
    { "DE", 16, RDP_REG_GENERAL },   { "HL", 16, RDP_REG_GENERAL },
    { "IX", 16, RDP_REG_GENERAL },   { "IY", 16, RDP_REG_GENERAL },
    { "SP", 16, RDP_REG_STACK },     { "PC", 16, RDP_REG_POINTER },
    { "AF'", 16, RDP_REG_GENERAL },  { "BC'", 16, RDP_REG_GENERAL },
    { "DE'", 16, RDP_REG_GENERAL },  { "HL'", 16, RDP_REG_GENERAL },
    { "I", 8, RDP_REG_CONTROL },     { "R", 8, RDP_REG_CONTROL },
    { "IM", 8, RDP_REG_CONTROL },    { "IFF1", 1, RDP_REG_CONTROL },
    { "IFF2", 1, RDP_REG_CONTROL },  { "MEMPTR", 16, RDP_REG_CONTROL },
    { "T", 32, RDP_REG_CONTROL },    { "7FFD", 8, RDP_REG_CONTROL },
    { "1FFD", 8, RDP_REG_CONTROL },
};

/* Where each register is in Z80Regs (the T-state of the frame is the CPU's
 * count, not a register). */
static const size_t PLACE[ZX_REG_COUNT - 1] = {
    offsetof(Z80Regs, af), offsetof(Z80Regs, bc), offsetof(Z80Regs, de),
    offsetof(Z80Regs, hl), offsetof(Z80Regs, ix), offsetof(Z80Regs, iy),
    offsetof(Z80Regs, sp), offsetof(Z80Regs, pc), offsetof(Z80Regs, af2),
    offsetof(Z80Regs, bc2), offsetof(Z80Regs, de2), offsetof(Z80Regs, hl2),
    offsetof(Z80Regs, i), offsetof(Z80Regs, r), offsetof(Z80Regs, im),
    offsetof(Z80Regs, iff1), offsetof(Z80Regs, iff2), offsetof(Z80Regs, wz),
};

static const RdpFlag FLAGS[] = {
    { "S", ZX_REG_AF, 7, 1 }, { "Z", ZX_REG_AF, 6, 1 }, { "Y", ZX_REG_AF, 5, 1 },
    { "H", ZX_REG_AF, 4, 1 }, { "X", ZX_REG_AF, 3, 1 }, { "P/V", ZX_REG_AF, 2, 1 },
    { "N", ZX_REG_AF, 1, 1 }, { "C", ZX_REG_AF, 0, 1 },
};

#define HALVES(hi, lo, reg) { hi, reg, 8, 8, 1 }, { lo, reg, 0, 8, 1 }

/* The 128K's and the +2A's last (the 48K has the others). */
static const RdpField FIELDS[] = {
    HALVES("A", "F", ZX_REG_AF),     HALVES("B", "C", ZX_REG_BC),
    HALVES("D", "E", ZX_REG_DE),     HALVES("H", "L", ZX_REG_HL),
    HALVES("IXH", "IXL", ZX_REG_IX), HALVES("IYH", "IYL", ZX_REG_IY),
    { "7FFD", ZX_REG_7FFD, 0, 8, 1 },
    { "1FFD", ZX_REG_1FFD, 0, 8, 1 },
};

static const RdpView VIEWS[] = {
    { "Z80", RDP_ALWAYS, 0 },
};

/* The 48K has the first two; the AY's registers are `ay_bits` long (5
 * with Turbo Sound: the second chip's at 10h-1Fh). */
#define SPACES_WITH_AY(ay_bits)                                                           \
    {                                                                                     \
        { "memory", 0, 16, 0, 0 },                                                        \
        { "io", 0, 16, 0, 0 },                                                            \
        { "bank", 3, 14, 0, 8 },                                                          \
        { "ay", 0, ay_bits, 0, 0 },                                                       \
    }

static const RdpSpace SPACES[] = SPACES_WITH_AY(4);
static const RdpSpace SPACES_TURBO_SOUND[] = SPACES_WITH_AY(5);

static const RdpPointer POINTERS[] = {
    { "PC", ZX_SPACE_MEMORY, RDP_NO_REGISTER, ZX_REG_PC, RDP_POINT_CODE, RDP_ALWAYS },
    { "SP", ZX_SPACE_MEMORY, RDP_NO_REGISTER, ZX_REG_SP, RDP_POINT_STACK, RDP_ALWAYS },
    { "HL", ZX_SPACE_MEMORY, RDP_NO_REGISTER, ZX_REG_HL, RDP_POINT_DATA, RDP_ALWAYS },
    { "DE", ZX_SPACE_MEMORY, RDP_NO_REGISTER, ZX_REG_DE, RDP_POINT_DATA, RDP_ALWAYS },
    { "IX", ZX_SPACE_MEMORY, RDP_NO_REGISTER, ZX_REG_IX, RDP_POINT_DATA, RDP_ALWAYS },
    { "IY", ZX_SPACE_MEMORY, RDP_NO_REGISTER, ZX_REG_IY, RDP_POINT_DATA, RDP_ALWAYS },
};

#define DESCRIBE(registers, fields, spaces, space_count)                                  \
    {                                                                                     \
        "zx", "z80",                                                                      \
        RDP_CAN_WRITE_REGISTERS | RDP_CAN_WRITE_MEMORY | RDP_CAN_STEP_OVER |              \
            RDP_CAN_STEP_OUT | RDP_CAN_STEP_RANGE | RDP_CAN_BREAK_EXEC |                  \
            RDP_CAN_BREAK_MEMORY | RDP_CAN_BREAK_IO | RDP_CAN_BREAK_INTERRUPT,            \
        REGISTERS, registers,                                                             \
        FLAGS, (unsigned)CORE_ARRAY_COUNT(FLAGS),                                         \
        spaces, space_count,                                                              \
        FIELDS, fields,                                                                   \
        VIEWS, (unsigned)CORE_ARRAY_COUNT(VIEWS),                                         \
        POINTERS, (unsigned)CORE_ARRAY_COUNT(POINTERS),                                   \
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
    const uint8_t *regs = (const uint8_t *)&d->m->z.r;
    unsigned i;
    for (i = 0; i < ZX_REG_T; i++) {
        uint16_t word;
        if (REGISTERS[i].bits == 16) {
            memcpy(&word, regs + PLACE[i], sizeof word);
        } else {
            word = regs[PLACE[i]];
        }
        values[i] = rdp_value_of(word);
    }
    values[ZX_REG_T] = rdp_value_of(d->m->z.t);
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
    Z80Regs *r = &d->m->z.r;
    uint8_t *regs = (uint8_t *)r;
    uint64_t value = rdp_value_u64(v);
    if (index == ZX_REG_7FFD && paged(d) && value <= 0xFFu) {
        zx_machine_set_paging(d->m, (uint8_t)value, d->m->port_1ffd);   /* its lock too */
        return true;
    }
    if (index == ZX_REG_1FFD && paged_1ffd(d) && value <= 0xFFu) {
        zx_machine_set_paging(d->m, d->m->port_7ffd, (uint8_t)value);
        return true;
    }
    if (index >= ZX_REG_T || value >> REGISTERS[index].bits != 0 ||
        (index == ZX_REG_IM && value > 2)) {
        return false;   /* the T-state is time, not a register */
    }
    if (REGISTERS[index].bits == 16) {
        uint16_t word = (uint16_t)value;
        memcpy(regs + PLACE[index], &word, sizeof word);
    } else {
        regs[PLACE[index]] = (uint8_t)value;
    }
    if (index == ZX_REG_PC) {
        r->halted = false;   /* it goes on from there */
    }
    return true;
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
    case ZX_SPACE_AY:   return zx_ay_reg(&d->m->ay[a >> 4], a & 15u);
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

/* The instruction at `address`, from the memory the CPU sees. */
static void decode_at(const ZxMachine *m, uint16_t address, Z80IsaInsn *insn)
{
    uint8_t code[Z80ISA_MAX_LENGTH];
    unsigned i;
    for (i = 0; i < Z80ISA_MAX_LENGTH; i++) {
        code[i] = zx_machine_peek(m, (uint16_t)(address + i));
    }
    z80isa_decode(code, Z80ISA_MAX_LENGTH, address, insn);
}

/* An instruction's flow as the protocol's. */
static RdpFlow flow_of(const Z80IsaInsn *insn)
{
    switch (insn->flow) {
    case Z80ISA_FLOW_CALL:
    case Z80ISA_FLOW_REPEAT: return RDP_FLOW_CALL;
    case Z80ISA_FLOW_RETURN: return RDP_FLOW_RETURN;
    default:                 return RDP_FLOW_NEXT;
    }
}

static unsigned disassemble(void *user, const RdpAddress *at, RdpInsn *out, unsigned count)
{
    ZxDebug *d = (ZxDebug *)user;
    uint16_t address = (uint16_t)at->offset;
    unsigned n, i;
    if (at->space != ZX_SPACE_MEMORY) {
        return 0;
    }
    for (n = 0; n < count; n++) {
        Z80IsaInsn insn;
        decode_at(d->m, address, &insn);
        out[n].at.space = ZX_SPACE_MEMORY;
        out[n].at.segment = 0;
        out[n].at.offset = address;
        out[n].length = insn.length;
        out[n].flow = (uint8_t)flow_of(&insn);
        for (i = 0; i < insn.length; i++) {
            out[n].bytes[i] = zx_machine_peek(d->m, (uint16_t)(address + i));
        }
        z80isa_format(&insn, out[n].text, sizeof out[n].text);
        address = (uint16_t)(address + insn.length);
    }
    return n;
}

static void position(void *user, RdpAddress *out)
{
    ZxDebug *d = (ZxDebug *)user;
    out->space = ZX_SPACE_MEMORY;
    out->segment = 0;
    out->offset = d->m->z.r.pc.w;
}

/* ---- Goals (rdp_goals): the Z80's part ----------------------------------------- */

static uint64_t op_here(void *user)
{
    return ((ZxDebug *)user)->m->z.r.pc.w;
}

static bool op_code_address(void *user, const RdpAddress *at, uint64_t *out)
{
    CORE_UNUSED(user);
    *out = at->offset & 0xFFFFu;
    return at->space == ZX_SPACE_MEMORY && at->offset <= 0xFFFFu;
}

static void op_stack(void *user, RdpStackMark *out)
{
    out->segment = 0;
    out->pointer = ((ZxDebug *)user)->m->z.r.sp.w;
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
    if (address == 0x28 && kind == ZX_ROM_EDITOR128) {
        *length = 3;                                   /* the ROM 1 routine's word */
    } else if (address == 0x28 && (calc = calc_length(m, (uint16_t)(pc + 1u))) > 0) {
        *length = 1u + calc;
    }
    return true;
}

static RdpFlow op_flow(void *user, unsigned *length)
{
    const ZxMachine *m = ((ZxDebug *)user)->m;
    Z80IsaInsn insn;
    decode_at(m, m->z.r.pc.w, &insn);
    *length = insn.length;
    if (insn.op == Z80ISA_RST && insn.has_target) {
        return rom_restart(m, (uint8_t)insn.target, length) ? RDP_FLOW_CALL : RDP_FLOW_NEXT;
    }
    return flow_of(&insn);
}

static uint64_t op_after(void *user, unsigned length)
{
    return (uint16_t)(((ZxDebug *)user)->m->z.r.pc.w + length);
}

/* PC stays on the HALT; the interrupt returns after it. */
static bool op_halted(void *user, uint64_t *resume)
{
    const Z80 *z = &((ZxDebug *)user)->m->z;
    *resume = (uint16_t)(z->r.pc.w + 1u);
    return z->r.halted;
}

static uint64_t op_interrupts(void *user)
{
    return ((ZxDebug *)user)->m->z.interrupts;
}

static void op_set_breakpoints(void *user, const uint64_t *at, unsigned count)
{
    ZxDebug *d = (ZxDebug *)user;
    unsigned i;
    for (i = 0; i < d->break_count; i++) {
        zx_machine_set_breakpoint(d->m, d->breaks[i], false);
    }
    core_free(d->breaks);
    d->breaks = (uint16_t *)core_alloc((count ? count : 1u) * sizeof(uint16_t));
    for (i = 0; i < count; i++) {
        d->breaks[i] = (uint16_t)at[i];
        zx_machine_set_breakpoint(d->m, d->breaks[i], true);
    }
    d->break_count = count;
}

static void op_skip_breakpoint(void *user)
{
    z80_skip_mark(&((ZxDebug *)user)->m->z);
}

/* Memory (by the CPU's addresses or a bank's), port and interrupt
 * breakpoints as the machine's watches. */
static bool op_set_watches(void *user, const RdpBreak *list, unsigned count)
{
    ZxDebug *d = (ZxDebug *)user;
    ZxWatch *watches = (ZxWatch *)core_alloc((count ? count : 1u) * sizeof(ZxWatch));
    unsigned i;
    bool ok = true;
    for (i = 0; i < count && ok; i++) {
        const RdpBreak *b = &list[i];
        uint64_t length = b->length ? b->length : 1, first = b->at.offset, limit = 0x10000;
        ZxWatch *w = &watches[i];
        w->access = (uint8_t)((b->access & RDP_ACCESS_READ ? ZX_WATCH_READ : 0u) |
                              (b->access & RDP_ACCESS_WRITE ? ZX_WATCH_WRITE : 0u));
        switch (b->kind) {
        case RDP_BREAK_MEMORY:
            w->kind = ZX_WATCH_MEMORY;
            if (b->at.space == ZX_SPACE_BANK && paged(d)) {
                w->kind = ZX_WATCH_BANK;
                ok = b->at.segment < d->m->model->bank_count && first < ZX_PAGE_SIZE;
                first += b->at.segment * ZX_PAGE_SIZE;
                limit = (uint64_t)d->m->model->bank_count * ZX_PAGE_SIZE;
            } else {
                ok = b->at.space == ZX_SPACE_MEMORY;
            }
            break;
        case RDP_BREAK_IO:
            w->kind = ZX_WATCH_PORT;
            break;
        case RDP_BREAK_INTERRUPT:
            w->kind = ZX_WATCH_INTERRUPT;
            limit = ZX_VECTOR_IM2 + 0x100u;
            break;
        default:
            ok = false;
            break;
        }
        ok = ok && first + length <= limit;
        w->first = (uint32_t)first;
        w->last = (uint32_t)(first + length - 1u);
    }
    if (ok) {
        zx_machine_set_watches(d->m, watches, count);
    }
    core_free(watches);
    return ok;
}

static RdpStop op_execute(void *user, bool one, RdpStopInfo *info)
{
    ZxMachine *m = ((ZxDebug *)user)->m;
    EmuTime span = one ? 1u : m->model->cpu_hz / 1000u;
    unsigned watch;
    switch (zx_machine_run(m, zx_machine_now(m) + span)) {
    case ZX_STOP_BREAK:
        return RDP_STOP_BREAK;
    case ZX_STOP_WATCH:
        if (!zx_machine_watch_hit(m, &watch)) {
            return RDP_STOP_NONE;
        }
        info->breakpoint = (int)watch;
        return RDP_STOP_BREAK;
    default:
        return RDP_STOP_NONE;
    }
}

static const RdpGoalOps GOAL_OPS = {
    op_here, op_code_address, op_stack, op_flow, op_after, op_halted, op_interrupts,
    op_set_breakpoints, op_set_watches, op_skip_breakpoint, op_execute
};

static bool set_breakpoints(void *user, const RdpBreak *list, unsigned count)
{
    return rdp_goals_set_breakpoints(&((ZxDebug *)user)->goals, list, count);
}

static void hits(void *user, uint32_t *out, unsigned count)
{
    rdp_goals_hits(&((ZxDebug *)user)->goals, out, count);
}

static void start(void *user, const RdpGoal *goal)
{
    rdp_goals_start(&((ZxDebug *)user)->goals, goal);
}

static RdpStop run(void *user, RdpStopInfo *info)
{
    return rdp_goals_run(&((ZxDebug *)user)->goals, info);
}

static void pause(void *user)
{
    rdp_goals_pause(&((ZxDebug *)user)->goals);
}

/* ---- Object ------------------------------------------------------------------- */

ZxDebug *zx_debug_create(ZxMachine *m)
{
    ZxDebug *d = CORE_NEW(ZxDebug);
    d->m = m;
    d->target.user = d;
    d->target.describe = describe;
    d->target.read_registers = read_registers;
    d->target.write_register = write_register;
    d->target.read_memory = read_memory;
    d->target.write_memory = write_memory;
    d->target.disassemble = disassemble;
    d->target.position = position;
    d->target.translate = translate;
    d->target.set_breakpoints = set_breakpoints;
    d->target.hits = hits;
    d->target.start = start;
    d->target.run = run;
    d->target.pause = pause;
    rdp_goals_init(&d->goals, &GOAL_OPS, d, &d->target);
    return d;
}

void zx_debug_destroy(ZxDebug *d)
{
    if (d == NULL) {
        return;
    }
    rdp_goals_fini(&d->goals);   /* clears its breakpoints */
    zx_machine_set_watches(d->m, NULL, 0);
    core_free(d->breaks);
    core_free(d);
}

const RdpTarget *zx_debug_target(ZxDebug *d)
{
    return &d->target;
}
