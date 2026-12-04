/*
 * emu/pc/pc_debug.c - The PC as a debug target.
 */
#include "emu/pc/pc_debug.h"

#include "core/alloc.h"
#include "rdp/rdp_goals.h"

#include <stdio.h>
#include <string.h>

struct PcDebug {
    PcMachine   *m;
    X86Cpu      *cpu;
    RdpTarget    target;
    RdpGoals     goals;
    PcDebugEnded ended;
    void        *ended_user;
};

/* ---- Description ---------------------------------------------------------- */

static const RdpRegister REGISTERS[PC_REG_COUNT] = {
    { "EAX", 32, RDP_REG_GENERAL },  { "ECX", 32, RDP_REG_GENERAL },
    { "EDX", 32, RDP_REG_GENERAL },  { "EBX", 32, RDP_REG_GENERAL },
    { "ESP", 32, RDP_REG_STACK },    { "EBP", 32, RDP_REG_GENERAL },
    { "ESI", 32, RDP_REG_GENERAL },  { "EDI", 32, RDP_REG_GENERAL },
    { "EIP", 32, RDP_REG_POINTER },  { "EFLAGS", 32, RDP_REG_FLAGS },
    { "ES", 16, RDP_REG_SEGMENT },   { "CS", 16, RDP_REG_SEGMENT },
    { "SS", 16, RDP_REG_SEGMENT },   { "DS", 16, RDP_REG_SEGMENT },
    { "FS", 16, RDP_REG_SEGMENT },   { "GS", 16, RDP_REG_SEGMENT },
    { "CR0", 32, RDP_REG_CONTROL },
    { "ST0", 80, RDP_REG_FLOAT }, { "ST1", 80, RDP_REG_FLOAT }, { "ST2", 80, RDP_REG_FLOAT },
    { "ST3", 80, RDP_REG_FLOAT }, { "ST4", 80, RDP_REG_FLOAT }, { "ST5", 80, RDP_REG_FLOAT },
    { "ST6", 80, RDP_REG_FLOAT }, { "ST7", 80, RDP_REG_FLOAT },
    { "FCW", 16, RDP_REG_CONTROL }, { "FSW", 16, RDP_REG_FLAGS }, { "FTW", 16, RDP_REG_CONTROL },
};

static const RdpFlag FLAGS[] = {
    { "CF", PC_REG_EFLAGS, 0, 1 },   { "PF", PC_REG_EFLAGS, 2, 1 },
    { "AF", PC_REG_EFLAGS, 4, 1 },   { "ZF", PC_REG_EFLAGS, 6, 1 },
    { "SF", PC_REG_EFLAGS, 7, 1 },   { "TF", PC_REG_EFLAGS, 8, 1 },
    { "IF", PC_REG_EFLAGS, 9, 1 },   { "DF", PC_REG_EFLAGS, 10, 1 },
    { "OF", PC_REG_EFLAGS, 11, 1 },  { "IOPL", PC_REG_EFLAGS, 12, 2 },
    { "NT", PC_REG_EFLAGS, 14, 1 },  { "RF", PC_REG_EFLAGS, 16, 1 },
    { "VM", PC_REG_EFLAGS, 17, 1 },  { "PE", PC_REG_CR0, 0, 1 },
};

static const RdpSpace SPACES[] = {
    { "memory", 16, 16, 0, 0 },
    { "linear", 0, 32, 0, 0 },
    { "physical", 0, 32, 0, 0 },
    { "io", 0, 16, 0, 0 },
    { "protected", 16, 32, 0, 0 },
};

/* The registers by their real-mode names (view 0 while VM is set, a
 * program under the EMM386 equivalent; view 1 while PE is clear) and
 * their 32-bit names (view 2); the segments in all. */
enum { REAL = 1 | 2, WIDE = 4, BOTH = 7, FLAG_VM = 12, FLAG_PE = 13 };

#define BYTE_PARTS(x, reg) { x "H", reg, 8, 8, REAL }, { x "L", reg, 0, 8, REAL }

static const RdpField FIELDS[] = {
    { "AX", PC_REG_EAX, 0, 16, REAL }, BYTE_PARTS("A", PC_REG_EAX),
    { "BX", PC_REG_EBX, 0, 16, REAL }, BYTE_PARTS("B", PC_REG_EBX),
    { "CX", PC_REG_ECX, 0, 16, REAL }, BYTE_PARTS("C", PC_REG_ECX),
    { "DX", PC_REG_EDX, 0, 16, REAL }, BYTE_PARTS("D", PC_REG_EDX),
    { "SI", PC_REG_ESI, 0, 16, REAL },   { "DI", PC_REG_EDI, 0, 16, REAL },
    { "BP", PC_REG_EBP, 0, 16, REAL },   { "SP", PC_REG_ESP, 0, 16, REAL },
    { "IP", PC_REG_EIP, 0, 16, REAL },
    { "EAX", PC_REG_EAX, 0, 32, WIDE },  { "EBX", PC_REG_EBX, 0, 32, WIDE },
    { "ECX", PC_REG_ECX, 0, 32, WIDE },  { "EDX", PC_REG_EDX, 0, 32, WIDE },
    { "ESI", PC_REG_ESI, 0, 32, WIDE },  { "EDI", PC_REG_EDI, 0, 32, WIDE },
    { "EBP", PC_REG_EBP, 0, 32, WIDE },  { "ESP", PC_REG_ESP, 0, 32, WIDE },
    { "EIP", PC_REG_EIP, 0, 32, WIDE },
    { "CS", PC_REG_CS, 0, 16, BOTH },    { "DS", PC_REG_DS, 0, 16, BOTH },
    { "ES", PC_REG_ES, 0, 16, BOTH },    { "SS", PC_REG_SS, 0, 16, BOTH },
    { "FS", PC_REG_FS, 0, 16, BOTH },    { "GS", PC_REG_GS, 0, 16, BOTH },
    { "FLAGS", PC_REG_EFLAGS, 0, 16, REAL }, { "EFLAGS", PC_REG_EFLAGS, 0, 32, WIDE },
    { "CR0", PC_REG_CR0, 0, 32, WIDE },
    { "ST0", PC_REG_ST0, 0, 80, BOTH }, { "ST1", PC_REG_ST0 + 1, 0, 80, BOTH },
    { "ST2", PC_REG_ST0 + 2, 0, 80, BOTH }, { "ST3", PC_REG_ST0 + 3, 0, 80, BOTH },
    { "ST4", PC_REG_ST0 + 4, 0, 80, BOTH }, { "ST5", PC_REG_ST0 + 5, 0, 80, BOTH },
    { "ST6", PC_REG_ST0 + 6, 0, 80, BOTH }, { "ST7", PC_REG_ST0 + 7, 0, 80, BOTH },
    { "FCW", PC_REG_FCW, 0, 16, BOTH }, { "FSW", PC_REG_FSW, 0, 16, BOTH },
    { "FTW", PC_REG_FTW, 0, 16, BOTH },
};

static const RdpView VIEWS[] = {
    { "V86 mode", FLAG_VM, 1 },
    { "real mode", FLAG_PE, 0 },
    { "32-bit", RDP_ALWAYS, 0 },
};

/* By segment:offset in real and V86 mode, by selector:offset in protected mode. */
static const RdpPointer POINTERS[] = {
    { "CS:IP", PC_SPACE_MEMORY, PC_REG_CS, PC_REG_EIP, RDP_POINT_CODE, REAL },
    { "SS:SP", PC_SPACE_MEMORY, PC_REG_SS, PC_REG_ESP, RDP_POINT_STACK, REAL },
    { "SS:BP", PC_SPACE_MEMORY, PC_REG_SS, PC_REG_EBP, RDP_POINT_STACK, REAL },
    { "DS:SI", PC_SPACE_MEMORY, PC_REG_DS, PC_REG_ESI, RDP_POINT_DATA, REAL },
    { "ES:DI", PC_SPACE_MEMORY, PC_REG_ES, PC_REG_EDI, RDP_POINT_DATA, REAL },
    { "CS:EIP", PC_SPACE_PROTECTED, PC_REG_CS, PC_REG_EIP, RDP_POINT_CODE, WIDE },
    { "SS:ESP", PC_SPACE_PROTECTED, PC_REG_SS, PC_REG_ESP, RDP_POINT_STACK, WIDE },
    { "SS:EBP", PC_SPACE_PROTECTED, PC_REG_SS, PC_REG_EBP, RDP_POINT_STACK, WIDE },
    { "DS:ESI", PC_SPACE_PROTECTED, PC_REG_DS, PC_REG_ESI, RDP_POINT_DATA, WIDE },
    { "ES:EDI", PC_SPACE_PROTECTED, PC_REG_ES, PC_REG_EDI, RDP_POINT_DATA, WIDE },
};

static const RdpDescription DESCRIPTION = {
    "pc", "386",
    RDP_CAN_WRITE_REGISTERS | RDP_CAN_WRITE_MEMORY | RDP_CAN_STEP_OVER | RDP_CAN_STEP_OUT |
        RDP_CAN_STEP_RANGE | RDP_CAN_BREAK_EXEC | RDP_CAN_BREAK_MEMORY | RDP_CAN_BREAK_IO |
        RDP_CAN_BREAK_INTERRUPT | RDP_CAN_BREAK_MODE,
    REGISTERS, PC_REG_COUNT,
    FLAGS, (unsigned)CORE_ARRAY_COUNT(FLAGS),
    SPACES, (unsigned)CORE_ARRAY_COUNT(SPACES),
    FIELDS, (unsigned)CORE_ARRAY_COUNT(FIELDS),
    VIEWS, (unsigned)CORE_ARRAY_COUNT(VIEWS),
    POINTERS, (unsigned)CORE_ARRAY_COUNT(POINTERS),
};

static const RdpDescription *describe(void *user)
{
    CORE_UNUSED(user);
    return &DESCRIPTION;
}

/* ---- Registers and memory ---------------------------------------------------- */

static void read_registers(void *user, RdpValue *values)
{
    PcDebug *d = (PcDebug *)user;
    const X86State *s = x86_cpu_state_const(d->cpu);
    unsigned i;
    for (i = 0; i < 8; i++) {
        values[PC_REG_EAX + i] = rdp_value_of(s->regs[i]);
    }
    values[PC_REG_EIP] = rdp_value_of(s->eip);
    values[PC_REG_EFLAGS] = rdp_value_of(s->eflags);
    for (i = 0; i < X86_SEG_COUNT; i++) {
        values[PC_REG_ES + i] = rdp_value_of(s->seg[i].selector);
    }
    values[PC_REG_CR0] = rdp_value_of(s->cr[0]);
    for (i = 0; i < 8; i++) {   /* ST(i), from TOP */
        const X86F80 *r = &s->fpu.st[(((s->fpu.status >> 11) & 7u) + i) & 7u];
        values[PC_REG_ST0 + i] = rdp_value_of(r->sig);
        values[PC_REG_ST0 + i].bytes[8] = (uint8_t)r->se;
        values[PC_REG_ST0 + i].bytes[9] = (uint8_t)(r->se >> 8);
    }
    values[PC_REG_FCW] = rdp_value_of(s->fpu.control);
    values[PC_REG_FSW] = rdp_value_of(s->fpu.status);
    values[PC_REG_FTW] = rdp_value_of(s->fpu.tag);
}

static bool write_register(void *user, unsigned index, const RdpValue *v)
{
    PcDebug *d = (PcDebug *)user;
    X86State *s = x86_cpu_state(d->cpu);
    uint64_t value = rdp_value_u64(v);
    if (index < PC_REG_EIP) {
        s->regs[index] = (uint32_t)value;
    } else if (index == PC_REG_EIP) {
        s->eip = (uint32_t)value;
        x86_cpu_wake(d->cpu);
    } else if (index == PC_REG_EFLAGS) {
        s->eflags = ((uint32_t)value & 0x00037FD5u) | 0x2u;   /* the bits a 386 has */
    } else if (index >= PC_REG_ES && index <= PC_REG_GS) {
        x86_cpu_load_segment(d->cpu, index - PC_REG_ES, (uint16_t)value);
        if (index == PC_REG_CS) {
            x86_cpu_wake(d->cpu);
        }
    } else if (index >= PC_REG_ST0 && index < PC_REG_ST0 + 8) {
        X86F80 *r = &s->fpu.st[(((s->fpu.status >> 11) & 7u) + index - PC_REG_ST0) & 7u];
        r->sig = value;
        r->se = (uint16_t)(v->bytes[8] | v->bytes[9] << 8);
    } else if (index == PC_REG_FCW) {
        s->fpu.control = (uint16_t)value;
    } else if (index == PC_REG_FSW) {
        s->fpu.status = (uint16_t)value;
    } else if (index == PC_REG_FTW) {
        s->fpu.tag = (uint16_t)value;
    } else {
        return false;   /* CR0: the mode cannot change under the program */
    }
    return true;
}

/* The linear address of byte `i` of a memory, protected or linear address (offsets wrap in
 * their segment's width). */
static bool linear_of(const PcDebug *d, const RdpAddress *a, uint32_t i, uint32_t *out)
{
    uint32_t base, limit;
    bool big;
    switch (a->space) {
    case PC_SPACE_MEMORY:
        *out = ((a->segment & 0xFFFFu) << 4) + (uint32_t)((a->offset + i) & 0xFFFFu);
        return true;
    case PC_SPACE_PROTECTED:
        if (!x86_cpu_selector(d->cpu, (uint16_t)a->segment, &base, &limit, &big)) {
            return false;
        }
        *out = base + (uint32_t)(a->offset + i);
        return true;
    case PC_SPACE_LINEAR:
        *out = (uint32_t)(a->offset + i);
        return true;
    default:
        return false;
    }
}

/* The physical address of byte `i` of an address of any memory space (through the page
 * tables); false where none is mapped. */
static bool physical_of(const PcDebug *d, const RdpAddress *a, uint32_t i, uint32_t *out)
{
    uint32_t linear;
    if (a->space == PC_SPACE_PHYSICAL) {
        *out = (uint32_t)(a->offset + i);
        return true;
    }
    return linear_of(d, a, i, &linear) && x86_cpu_physical(d->cpu, linear, out);
}

static bool read_memory(void *user, const RdpAddress *at, uint8_t *out, uint32_t size)
{
    PcDebug *d = (PcDebug *)user;
    uint32_t i, phys = 0;
    if (at->space == PC_SPACE_IO) {
        for (i = 0; i < size; i++) {
            out[i] = pc_machine_peek(d->m, (uint16_t)(at->offset + i));
        }
        return at->offset + size <= 0x10000;
    }
    for (i = 0; i < size; i++) {   /* a translation a page (and where a segment wraps) */
        bool again = i == 0 || ((phys + 1) & X86_PAGE_MASK) == 0 ||
                     (at->space == PC_SPACE_MEMORY && ((at->offset + i) & 0xFFFF) == 0);
        if (again ? !physical_of(d, at, i, &phys) : (phys++, false)) {
            return false;
        }
        out[i] = x86_memmap_peek8(&d->m->memory, phys);
    }
    return true;
}

static bool write_memory(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size)
{
    PcDebug *d = (PcDebug *)user;
    uint32_t i, phys;
    if (at->space == PC_SPACE_IO) {
        if (at->offset + size > 0x10000) {
            return false;
        }
        for (i = 0; i < size; i++) {
            pc_machine_out(d->m, (uint16_t)(at->offset + i), data[i]);
        }
        return true;
    }
    for (i = 0; i < size; i++) {
        if (!physical_of(d, at, i, &phys)) {
            return false;
        }
        x86_memmap_write8(&d->m->memory, phys, data[i]);
    }
    return true;
}

static bool translate(void *user, const RdpAddress *from, unsigned space, RdpAddress *out)
{
    PcDebug *d = (PcDebug *)user;
    uint32_t linear;
    out->space = (uint8_t)space;
    out->segment = 0;
    if (space == from->space) {
        *out = *from;
        return true;
    }
    if (space == PC_SPACE_LINEAR && linear_of(d, from, 0, &linear)) {
        out->offset = linear;
        return true;
    }
    if (space == PC_SPACE_PHYSICAL && from->space != PC_SPACE_IO &&
        physical_of(d, from, 0, &linear)) {
        out->offset = linear;
        return true;
    }
    return false;   /* to segment:offset there are many answers; to ports none */
}

/* Whether CS:EIP is protected mode's (a selector, 32-bit offsets), not real or V86 mode's. */
static bool protected_code(const PcDebug *d)
{
    const X86State *s = x86_cpu_state_const(d->cpu);
    return (s->cr[0] & 1u) && !(s->eflags & X86_FLAG_VM);
}

/* The 386's flow as the protocol's. */
static RdpFlow rdp_flow_of(X86Flow flow)
{
    switch (flow) {
    case X86_FLOW_CALL:   return RDP_FLOW_CALL;
    case X86_FLOW_RETURN: return RDP_FLOW_RETURN;
    default:              return RDP_FLOW_NEXT;
    }
}

static unsigned disassemble(void *user, const RdpAddress *at, RdpInsn *out, unsigned count)
{
    PcDebug *d = (PcDebug *)user;
    RdpAddress a = *at;
    uint32_t base = 0, limit = 0xFFFFFFFFu, mask;
    bool code32 = false;
    unsigned n;
    switch (a.space) {
    case PC_SPACE_MEMORY:
        base = (a.segment & 0xFFFFu) << 4;
        break;
    case PC_SPACE_PROTECTED:
        if (!x86_cpu_selector(d->cpu, (uint16_t)a.segment, &base, &limit, &code32)) {
            return 0;
        }
        break;
    case PC_SPACE_LINEAR:
        code32 = protected_code(d) &&
                 (x86_cpu_state_const(d->cpu)->seg[X86_CS].attr & X86_SEG_ATTR_BIG) != 0;
        break;
    default:
        return 0;
    }
    mask = a.space == PC_SPACE_MEMORY || (a.space == PC_SPACE_PROTECTED && !code32)
               ? 0xFFFFu : 0xFFFFFFFFu;
    for (n = 0; n < count; n++) {
        RdpInsn *insn = &out[n];
        uint32_t eip = (uint32_t)a.offset, i;
        unsigned flow_length;
        size_t length = x86_cpu_disassemble(d->cpu, base, eip, code32, insn->text,
                                            sizeof(insn->text));
        if (length == 0) {
            length = 1;
            snprintf(insn->text, sizeof(insn->text), "db %02Xh",
                     x86_cpu_peek8(d->cpu, base + eip));
        }
        insn->at = a;
        insn->length = (uint8_t)length;
        insn->flow = (uint8_t)rdp_flow_of(x86_cpu_flow_at(d->cpu, base, eip, code32,
                                                          &flow_length));
        for (i = 0; i < length && i < sizeof(insn->bytes); i++) {
            insn->bytes[i] = x86_cpu_peek8(d->cpu, base + ((eip + i) & mask));
        }
        a.offset = (a.offset + length) & mask;
    }
    return n;
}

static void position(void *user, RdpAddress *out)
{
    PcDebug *d = (PcDebug *)user;
    const X86State *s = x86_cpu_state_const(d->cpu);
    bool wide = protected_code(d);
    out->space = wide ? PC_SPACE_PROTECTED : PC_SPACE_MEMORY;
    out->segment = s->seg[X86_CS].selector;
    out->offset = wide && (s->seg[X86_CS].attr & X86_SEG_ATTR_BIG) ? s->eip : s->eip & 0xFFFF;
}

/* ---- Goals (rdp_goals): the 386's part ---------------------------------------- */

/* The physical address of linear address `linear` (all ones where nothing is mapped). */
static uint64_t physical(const PcDebug *d, uint32_t linear)
{
    uint32_t phys;
    return x86_cpu_physical(d->cpu, linear, &phys) ? phys : 0xFFFFFFFFu;
}

static uint64_t op_here(void *user)
{
    const PcDebug *d = (const PcDebug *)user;
    const X86State *s = x86_cpu_state_const(d->cpu);
    return physical(d, s->seg[X86_CS].base + s->eip);
}

static bool op_code_address(void *user, const RdpAddress *at, uint64_t *out)
{
    uint32_t phys;
    if (!physical_of((const PcDebug *)user, at, 0, &phys)) {
        return false;
    }
    *out = phys;
    return true;
}

static void op_stack(void *user, RdpStackMark *out)
{
    const X86State *s = x86_cpu_state_const(((const PcDebug *)user)->cpu);
    out->segment = s->seg[X86_SS].selector;
    out->pointer = s->seg[X86_SS].attr & X86_SEG_ATTR_BIG ? s->regs[X86_ESP]
                                                          : s->regs[X86_ESP] & 0xFFFF;
}

static RdpFlow op_flow(void *user, unsigned *length)
{
    return rdp_flow_of(x86_cpu_flow(((PcDebug *)user)->cpu, length));
}

static uint64_t op_after(void *user, unsigned length)
{
    const PcDebug *d = (const PcDebug *)user;
    const X86State *s = x86_cpu_state_const(d->cpu);
    uint32_t mask = s->seg[X86_CS].attr & X86_SEG_ATTR_BIG ? 0xFFFFFFFFu : 0xFFFFu;
    return physical(d, s->seg[X86_CS].base + ((s->eip + length) & mask));
}

/* After HLT, EIP is already past it. */
static bool op_halted(void *user, uint64_t *resume)
{
    *resume = op_here(user);
    return x86_cpu_halted(((PcDebug *)user)->cpu);
}

static uint64_t op_interrupts(void *user)
{
    return x86_cpu_interrupts(((PcDebug *)user)->cpu);
}

static void op_set_breakpoints(void *user, const uint64_t *at, unsigned count)
{
    PcDebug *d = (PcDebug *)user;
    uint32_t *list = (uint32_t *)core_alloc((count ? count : 1u) * sizeof(uint32_t));
    unsigned i;
    for (i = 0; i < count; i++) {
        list[i] = (uint32_t)at[i];
    }
    x86_cpu_set_breakpoints(d->cpu, list, count);
    core_free(list);
}

static void op_skip_breakpoint(void *user)
{
    x86_cpu_skip_breakpoint(((PcDebug *)user)->cpu);
}

/* The memory, port and interrupt breakpoints, as the CPU's watches (memory by physical
 * address, as it is now). */
static bool op_set_watches(void *user, const RdpBreak *list, unsigned count)
{
    PcDebug *d = (PcDebug *)user;
    X86Watch *watches = (X86Watch *)core_alloc((count ? count : 1u) * sizeof(X86Watch));
    unsigned i;
    bool ok = true;
    for (i = 0; i < count && ok; i++) {
        const RdpBreak *b = &list[i];
        uint64_t length = b->length ? b->length : 1;
        uint32_t first = (uint32_t)b->at.offset;
        X86Watch *w = &watches[i];
        w->access = (uint8_t)((b->access & RDP_ACCESS_READ ? X86_PAGE_WATCH_READ : 0) |
                              (b->access & RDP_ACCESS_WRITE ? X86_PAGE_WATCH_WRITE : 0));
        switch (b->kind) {
        case RDP_BREAK_MEMORY:
            w->kind = X86_WATCH_MEMORY;
            ok = physical_of(d, &b->at, 0, &first);
            break;
        case RDP_BREAK_IO:
            w->kind = X86_WATCH_PORT;
            ok = b->at.offset + length <= 0x10000;
            break;
        case RDP_BREAK_INTERRUPT:
            w->kind = X86_WATCH_INTERRUPT;
            ok = b->at.offset + length <= 0x100;
            break;
        case RDP_BREAK_MODE:
            w->kind = X86_WATCH_MODE;
            first = 0;
            length = 1;
            break;
        default:
            ok = false;
            break;
        }
        w->first = first;
        w->last = first + (uint32_t)length - 1;
    }
    if (ok) {
        x86_cpu_set_watches(d->cpu, watches, count);
    }
    core_free(watches);
    return ok;
}

/* A trap ends the program when the DOS says so; else it is a fault. */
static RdpStop op_execute(void *user, bool one, RdpStopInfo *info)
{
    PcDebug *d = (PcDebug *)user;
    PcStop ps = pc_machine_run(d->m, one ? 1u : d->m->config.cpu_hz / 1000u);
    size_t watch;
    uint32_t where;
    bool write;
    switch (ps) {
    case PC_STOP_NONE:  return RDP_STOP_NONE;
    case PC_STOP_BREAK: return RDP_STOP_BREAK;
    case PC_STOP_WATCH:
        if (!x86_cpu_watch_hit(d->cpu, &watch, &where, &write)) {
            return RDP_STOP_NONE;
        }
        info->breakpoint = (int)watch;
        return RDP_STOP_BREAK;
    default:
        return ps == PC_STOP_TRAP && d->ended != NULL &&
                       d->ended(d->ended_user, &info->exit_code)
                   ? RDP_STOP_ENDED : RDP_STOP_FAULT;
    }
}

static const RdpGoalOps GOAL_OPS = {
    op_here, op_code_address, op_stack, op_flow, op_after, op_halted, op_interrupts,
    op_set_breakpoints, op_set_watches, op_skip_breakpoint, op_execute
};

static bool set_breakpoints(void *user, const RdpBreak *list, unsigned count)
{
    return rdp_goals_set_breakpoints(&((PcDebug *)user)->goals, list, count);
}

static void hits(void *user, uint32_t *out, unsigned count)
{
    rdp_goals_hits(&((PcDebug *)user)->goals, out, count);
}

static void start(void *user, const RdpGoal *goal)
{
    rdp_goals_start(&((PcDebug *)user)->goals, goal);
}

static RdpStop run(void *user, RdpStopInfo *info)
{
    return rdp_goals_run(&((PcDebug *)user)->goals, info);
}

static void pause(void *user)
{
    rdp_goals_pause(&((PcDebug *)user)->goals);
}

static const uint8_t *traces(void *user, size_t *size)
{
    return rdp_goals_traces(&((PcDebug *)user)->goals, size);
}

/* ---- Object ------------------------------------------------------------------- */

PcDebug *pc_debug_create(PcMachine *m, PcDebugEnded ended, void *user)
{
    PcDebug *d = CORE_NEW(PcDebug);
    d->m = m;
    d->cpu = m->cpu;
    d->ended = ended;
    d->ended_user = user;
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
    d->target.traces = traces;
    rdp_goals_init(&d->goals, &GOAL_OPS, d, &d->target);
    return d;
}

void pc_debug_destroy(PcDebug *d)
{
    if (d == NULL) {
        return;
    }
    rdp_goals_fini(&d->goals);
    x86_cpu_set_watches(d->cpu, NULL, 0);
    core_free(d);
}

const RdpTarget *pc_debug_target(PcDebug *d)
{
    return &d->target;
}
