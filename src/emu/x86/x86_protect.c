/*
 * emu/x86/x86_protect.c - Segmentation and protection (07 §2).
 *
 * Descriptors and segment loads, privilege checks, far transfers (direct,
 * through call gates, to other privilege levels), interrupts and
 * exceptions in every mode (IVT, IDT gates, stack switches through the
 * TSS, from and back to V86 mode), the I/O permission bitmap and the
 * instructions that examine descriptors. Checks follow the order and error
 * codes of the Intel 386 DX Programmer's Reference (chapters 6 and 9, and
 * the pages of each instruction).
 *
 * Transfers build their stack frame in a local copy of the stack segment
 * (Frame) and change registers only after the last check that can fault,
 * so a fault always restarts the instruction from a clean state.
 * Transfers to tasks (TSSs, task gates, IRET with NT) go to x86_task.c.
 */
#include "emu/x86/x86_internal.h"

#include "core/assert.h"

/* Gate types an IDT may hold (task, 16 and 32-bit interrupt and trap
 * gates), as a bit mask by type. */
#define IDT_GATE_TYPES 0xC0E0u   /* 5 6 7 E F */

/* A segment register in V86 mode: what a real-mode load gives, at DPL 3. */
#define V86_ATTR 0x00F3u

/* An unusable segment register (a null selector): no access at all. */
#define NULL_ATTR 0x0000u

/* EFLAGS bits a program may change, by mode (POPF; IRET adds RF), with
 * the model's own (the 486's AC and ID). */
#define FLAGS_REAL      0x7FD5u   /* CF PF AF ZF SF TF IF DF OF IOPL NT */
#define FLAGS_PROTECTED 0x4DD5u   /* the same without IF and IOPL */

/* Cycles in protected mode beyond the real-mode count already charged from
 * the opcode map: the model's (x86_model.c; A-02). */
#define COST(c, name) ((int64_t)(c)->model->costs.name)

/* A stack being built: a copy of its segment register, the new ESP, the
 * error code of the #SS a push beyond it raises, and the privilege its
 * writes have (a level 0 stack is written as supervisor from level 3). */
typedef struct Frame {
    X86Segment ss;
    X86Range   range;
    uint32_t   esp;
    uint32_t   error;
    bool       user;
} Frame;

/* ---- Descriptors ------------------------------------------------------------ */

static uint16_t gate_selector(const X86Desc *d)
{
    return (uint16_t)(d->lo >> 16);
}

static uint32_t gate_offset(const X86Desc *d, bool gate32)
{
    return (d->lo & 0xFFFFu) | (gate32 ? d->hi & 0xFFFF0000u : 0);
}
/* Reads the descriptor `selector` points to in the GDT or LDT; false when
 * it is beyond its table or the LDT is unusable. */
bool x86_desc_read(X86Cpu *c, uint16_t selector, X86Desc *d)
{
    const X86Segment *ldt = &c->s.ldtr;
    uint32_t base = c->s.gdtr.base, limit = c->s.gdtr.limit;
    if (selector & 4) {
        if (!(ldt->attr & X86_ATTR_P)) {
            return false;
        }
        base = ldt->base;
        limit = ldt->limit;
    }
    if ((uint32_t)(selector | 7u) > limit) {
        return false;
    }
    d->at = base + (selector & ~7u);
    d->lo = x86_system_read(c, d->at, 4);
    d->hi = x86_system_read(c, d->at + 4, 4);
    return true;
}

/* x86_desc_read, faulting `vector` with the selector's error code. */
void x86_desc_fetch(X86Cpu *c, uint16_t selector, X86Desc *d, unsigned vector, uint32_t ext)
{
    if (!x86_desc_read(c, selector, d)) {
        x86_fault_code(c, vector, x86_selector_error(selector, ext));
    }
}

/* Sets the accessed bit of a code or data descriptor, as loading it does. */
void x86_desc_touch(X86Cpu *c, X86Desc *d)
{
    if (!(d->hi & 0x100u)) {
        d->hi |= 0x100u;
        x86_system_write(c, d->at + 5, 1, (d->hi >> 8) & 0xFFu);
    }
}

void x86_segment_from_desc(X86Segment *s, uint16_t selector, const X86Desc *d)
{
    s->selector = selector;
    s->base = x86_desc_base(d);
    s->limit = x86_desc_limit(d);
    s->attr = (uint16_t)x86_desc_attr(d);
}

void x86_segment_null(X86Segment *s, uint16_t selector)
{
    s->selector = selector;
    s->base = 0;
    s->limit = 0;
    s->attr = NULL_ATTR;
}

void x86_segment_v86(X86Segment *s, uint16_t selector)
{
    s->selector = selector;
    s->base = (uint32_t)selector << 4;
    s->limit = 0xFFFF;
    s->attr = V86_ATTR;
}

/* ---- Ranges and modes --------------------------------------------------- */

static void range_of(const X86Segment *s, unsigned mode, X86Range *r)
{
    unsigned a = s->attr;
    uint32_t lo = 0, hi = s->limit;
    bool read = true, write = true;
    if (mode == X86_MODE_PROTECTED) {
        if ((a & (X86_ATTR_P | X86_ATTR_S)) != (X86_ATTR_P | X86_ATTR_S)) {
            read = write = false;
        } else if (a & X86_ATTR_CODE) {
            read = (a & X86_ATTR_READABLE) != 0;
            write = false;
        } else {
            write = (a & X86_ATTR_WRITABLE) != 0;
            if (a & X86_ATTR_EXPAND_DOWN) {
                uint32_t top = (a & X86_SEG_ATTR_BIG) ? 0xFFFFFFFFu : 0xFFFFu;
                lo = s->limit + 1;
                hi = top;
                if (s->limit >= top) {
                    read = write = false;
                }
            }
        }
    }
    r->read_lo = lo;
    r->write_lo = lo;
    r->read_span = read ? (int64_t)hi - lo : -1;
    r->write_span = write ? (int64_t)hi - lo : -1;
}

void x86_segment_update(X86Cpu *c, unsigned seg)
{
    range_of(&c->s.seg[seg], c->mode, &c->range[seg]);
}

void x86_mode_update(X86Cpu *c)
{
    unsigned mode = !(c->s.cr[0] & X86_CR0_PE) ? X86_MODE_REAL
                    : (c->s.eflags & X86_FLAG_VM) ? X86_MODE_V86
                                                  : X86_MODE_PROTECTED;
    unsigned seg;
    if (mode == X86_MODE_REAL) {
        c->cpl = 0;
    } else if (mode == X86_MODE_V86) {
        c->cpl = 3;
    } else if (c->mode == X86_MODE_REAL) {
        c->cpl = 0;   /* PE just set: level 0 until CS is loaded */
    }
    c->mode = (uint8_t)mode;
    x86_tlb_select(c);
    for (seg = 0; seg < X86_SEG_COUNT; seg++) {
        x86_segment_update(c, seg);
    }
}

void x86_segment_fault(X86Cpu *c, unsigned seg)
{
    x86_fault(c, seg == X86_SS ? X86_EXC_SS : X86_EXC_GP);
}

/* ---- Segment loads ---------------------------------------------------- */

/* A stack segment for privilege level `cpl`: #GP or #TS (`vector`) with
 * the selector unless it is a present writable data segment of that
 * level, #SS if absent. */
void x86_check_stack(X86Cpu *c, uint16_t selector, unsigned cpl, X86Desc *d, unsigned vector,
                        uint32_t ext)
{
    unsigned a;
    if (x86_selector_null(selector)) {
        x86_fault_code(c, vector, vector == X86_EXC_TS ? ext : 0);
    }
    x86_desc_fetch(c, selector, d, vector, ext);
    a = x86_desc_attr(d);
    if ((selector & 3u) != cpl || X86_ATTR_DPL(a) != cpl ||
        !x86_attr_writable_data(a)) {
        x86_fault_code(c, vector, x86_selector_error(selector, ext));
    }
    if (!(a & X86_ATTR_P)) {
        x86_fault_code(c, X86_EXC_SS, x86_selector_error(selector, ext));
    }
}

void x86_load_data_segment(X86Cpu *c, unsigned seg, uint16_t selector, unsigned vector)
{
    X86Segment *s = &c->s.seg[seg];
    unsigned a, dpl;
    X86Desc d;
    if (x86_selector_null(selector)) {
        x86_segment_null(s, selector);   /* allowed; using it faults */
        x86_segment_update(c, seg);
        return;
    }
    x86_desc_fetch(c, selector, &d, vector, 0);
    a = x86_desc_attr(&d);
    dpl = X86_ATTR_DPL(a);
    /* data, or readable code; unless conforming code, DPL >= CPL and RPL */
    if (!(a & X86_ATTR_S) || (a & (X86_ATTR_CODE | X86_ATTR_READABLE)) == X86_ATTR_CODE ||
        (!x86_attr_conforming_code(a) && ((selector & 3u) > dpl || c->cpl > dpl))) {
        x86_fault_code(c, vector, x86_selector_error(selector, 0));
    }
    x86_require_present(c, a, selector, 0);
    x86_desc_touch(c, &d);
    x86_segment_from_desc(s, selector, &d);
    x86_segment_update(c, seg);
}

void x86_load_segment_protected(X86Cpu *c, unsigned seg, uint16_t selector)
{
    X86Desc d;
    if (c->mode == X86_MODE_V86) {
        x86_segment_v86(&c->s.seg[seg], selector);
        x86_segment_update(c, seg);
        return;
    }
    c->budget -= COST(c, load_segment);
    if (seg != X86_SS) {
        x86_load_data_segment(c, seg, selector, X86_EXC_GP);
        return;
    }
    x86_check_stack(c, selector, c->cpl, &d, X86_EXC_GP, 0);
    x86_desc_touch(c, &d);
    x86_segment_from_desc(&c->s.seg[X86_SS], selector, &d);
    x86_segment_update(c, X86_SS);
}

void x86_cpu_sync(X86Cpu *c)
{
    c->resume = NULL;
    c->queue_active = false;
    x86_mode_update(c);
    if (c->mode == X86_MODE_PROTECTED) {
        c->cpl = c->s.seg[X86_CS].selector & 3u;
        x86_tlb_select(c);
    }
    x86_paging_update(c);
    if (CORE_UNLIKELY(c->watching_mode)) {   /* a service's switch to its client's code */
        x86_code_entered(c);
    }
}

void x86_cpu_last_interrupt(const X86Cpu *c, unsigned *vector, X86InterruptKind *kind)
{
    *vector = c->last_vector;
    *kind = (X86InterruptKind)c->last_kind;
}

static void load_segment(X86Cpu *c, unsigned seg, uint16_t selector)
{
    X86Segment *s = &c->s.seg[seg];
    X86Desc d;
    CORE_ASSERT(seg < X86_SEG_COUNT);
    switch (c->mode) {
    case X86_MODE_REAL:
        x86_load_segment_real(c, seg, selector);
        break;
    case X86_MODE_V86:
        x86_segment_v86(s, selector);
        break;
    default:   /* a service written in C: no privilege checks, no faults */
        if (x86_selector_null(selector) || !x86_desc_read(c, selector, &d)) {
            x86_segment_null(s, selector);
        } else {
            x86_segment_from_desc(s, selector, &d);
        }
        break;
    }
    x86_segment_update(c, seg);
}

void x86_cpu_load_segment(X86Cpu *c, unsigned seg, uint16_t selector)
{
    x86_mode_update(c);   /* the state may have been changed from outside */
    load_segment(c, seg, selector);
}

void x86_cpu_load_segments(X86Cpu *c, const uint16_t selectors[X86_SEG_COUNT])
{
    unsigned seg;
    x86_mode_update(c);
    for (seg = 0; seg < X86_SEG_COUNT; seg++) {
        load_segment(c, seg, selectors[seg]);
    }
}

/* Segment registers that point to data or nonconforming code more
 * privileged than the new CPL become null (returns to outer levels). */
static void drop_inner_segments(X86Cpu *c)
{
    static const uint8_t SEGS[] = { X86_ES, X86_DS, X86_FS, X86_GS };
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(SEGS); i++) {
        X86Segment *s = &c->s.seg[SEGS[i]];
        unsigned a = s->attr;
        if ((a & (X86_ATTR_P | X86_ATTR_S)) == (X86_ATTR_P | X86_ATTR_S) &&
            !x86_attr_conforming_code(a) && X86_ATTR_DPL(a) < c->cpl) {
            x86_segment_null(s, 0);
            x86_segment_update(c, SEGS[i]);
        }
    }
}

/* ---- Stack frames ------------------------------------------------------ */

static void frame_current(const X86Cpu *c, Frame *f)
{
    f->ss = c->s.seg[X86_SS];
    f->range = c->range[X86_SS];
    f->esp = c->s.regs[X86_ESP];
    f->error = 0;
    f->user = c->cpl == 3;
}

static void frame_push(X86Cpu *c, Frame *f, unsigned size, uint32_t v)
{
    bool big = (f->ss.attr & X86_SEG_ATTR_BIG) != 0;
    uint32_t sp = big ? f->esp - size : (f->esp - size) & 0xFFFFu;
    if (!x86_range_holds(f->range.write_lo, f->range.write_span, sp, size)) {
        x86_fault_code(c, X86_EXC_SS, f->error);
    }
    if (f->user) {
        x86_linear_write(c, f->ss.base + sp, size, v);   /* level 3 stays at level 3 */
    } else {
        x86_system_write(c, f->ss.base + sp, size, v);
    }
    f->esp = big ? sp : (f->esp & 0xFFFF0000u) | sp;
}

static void frame_commit(X86Cpu *c, const Frame *f)
{
    c->s.seg[X86_SS] = f->ss;
    c->s.regs[X86_ESP] = f->esp;
    x86_segment_update(c, X86_SS);
}

/* The stack of privilege level `cpl` from the current TSS. */
static void tss_stack(X86Cpu *c, unsigned cpl, Frame *f, uint32_t ext)
{
    const X86Segment *tr = &c->s.task;
    bool tss32 = (tr->attr & X86_TYPE_32BIT) != 0;
    uint32_t at = tss32 ? 4 + cpl * 8 : 2 + cpl * 4;
    uint32_t esp;
    uint16_t ss;
    X86Desc d;
    if (at + (tss32 ? 5u : 3u) > tr->limit) {
        x86_fault_code(c, X86_EXC_TS, x86_selector_error(tr->selector, ext));
    }
    esp = x86_system_read(c, tr->base + at, tss32 ? 4 : 2);
    ss = (uint16_t)x86_system_read(c, tr->base + at + (tss32 ? 4 : 2), 2);
    x86_check_stack(c, ss, cpl, &d, X86_EXC_TS, ext);
    x86_desc_touch(c, &d);
    x86_segment_from_desc(&f->ss, ss, &d);
    range_of(&f->ss, X86_MODE_PROTECTED, &f->range);
    f->esp = esp;
    f->error = x86_selector_error(ss, ext);
    f->user = false;   /* stacks in the TSS are for levels 0-2 */
}

/* ---- Code segments -------------------------------------------------------- */

/* The descriptor of a code segment to transfer to: #GP unless it is one. */
static unsigned code_target(X86Cpu *c, uint16_t selector, X86Desc *d, uint32_t ext)
{
    unsigned a;
    if (x86_selector_null(selector)) {
        x86_fault_code(c, X86_EXC_GP, ext);
    }
    x86_desc_fetch(c, selector, d, X86_EXC_GP, ext);
    a = x86_desc_attr(d);
    if ((a & (X86_ATTR_S | X86_ATTR_CODE)) != (X86_ATTR_S | X86_ATTR_CODE)) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, ext));
    }
    return a;
}

void x86_require_present(X86Cpu *c, unsigned a, uint16_t selector, uint32_t ext)
{
    if (!(a & X86_ATTR_P)) {
        x86_fault_code(c, X86_EXC_NP, x86_selector_error(selector, ext));
    }
}

/* A JMP or CALL straight to a code segment: conforming with DPL <= CPL,
 * or nonconforming with DPL = CPL and RPL <= CPL. */
static void check_direct_code(X86Cpu *c, uint16_t selector, unsigned a)
{
    bool ok = (a & X86_ATTR_CONFORMING) ? X86_ATTR_DPL(a) <= c->cpl
                                 : X86_ATTR_DPL(a) == c->cpl && (selector & 3u) <= c->cpl;
    if (!ok) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
    }
    x86_require_present(c, a, selector, 0);
}

static void check_offset(X86Cpu *c, const X86Desc *d, uint32_t offset, uint32_t ext)
{
    if (offset > x86_desc_limit(d)) {
        x86_fault_code(c, X86_EXC_GP, ext);
    }
}

/* Loads CS (its RPL becomes `cpl`, the new CPL) and EIP. */
static void enter_code(X86Cpu *c, uint16_t selector, const X86Desc *d, unsigned cpl, uint32_t eip)
{
    x86_segment_from_desc(&c->s.seg[X86_CS], (uint16_t)((selector & 0xFFFCu) | cpl), d);
    if (CORE_UNLIKELY(c->watching_mode)) {
        x86_code_entered(c);
    }
    c->cpl = (uint8_t)cpl;
    x86_tlb_select(c);
    c->s.eip = eip;
    x86_segment_update(c, X86_CS);
}

/* A far transfer in real or V86 mode. */
static void far_real(X86Cpu *c, uint16_t selector, uint32_t offset)
{
    if (offset > c->s.seg[X86_CS].limit) {
        x86_fault(c, X86_EXC_GP);
    }
    if (c->mode == X86_MODE_V86) {
        x86_segment_v86(&c->s.seg[X86_CS], selector);
        x86_segment_update(c, X86_CS);
    } else {
        x86_load_segment_real(c, X86_CS, selector);
    }
    c->s.eip = offset;
}

/* A JMP or CALL to these switches tasks (x86_task.c). */
static bool is_task_type(unsigned type)
{
    return type == X86_TYPE_TSS16 || type == X86_TYPE_TSS32 || type == X86_TYPE_TASK;
}

/* ---- JMP and CALL ---------------------------------------------------------- */

static void jump_gate(X86Cpu *c, uint16_t selector, const X86Desc *gate, unsigned a)
{
    uint16_t target = gate_selector(gate);
    uint32_t offset = gate_offset(gate, (a & X86_TYPE_32BIT) != 0);
    unsigned ta;
    X86Desc d;
    if (X86_ATTR_DPL(a) < c->cpl || X86_ATTR_DPL(a) < (selector & 3u)) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
    }
    x86_require_present(c, a, selector, 0);
    ta = code_target(c, target, &d, 0);
    if ((ta & X86_ATTR_CONFORMING) ? X86_ATTR_DPL(ta) > c->cpl : X86_ATTR_DPL(ta) != c->cpl) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(target, 0));
    }
    x86_require_present(c, ta, target, 0);
    check_offset(c, &d, offset, 0);
    x86_desc_touch(c, &d);
    c->budget -= COST(c, jump_gate) - COST(c, jump);
    enter_code(c, target, &d, c->cpl, offset);
}

void x86_far_jump(X86Cpu *c, uint16_t selector, uint32_t offset, unsigned size)
{
    X86Desc d;
    unsigned a;
    if (size == 2) {
        offset &= 0xFFFF;
    }
    if (c->mode != X86_MODE_PROTECTED) {
        far_real(c, selector, offset);
        return;
    }
    c->budget -= COST(c, jump);
    if (x86_selector_null(selector)) {
        x86_fault(c, X86_EXC_GP);
    }
    x86_desc_fetch(c, selector, &d, X86_EXC_GP, 0);
    a = x86_desc_attr(&d);
    if (a & X86_ATTR_S) {
        if (!(a & X86_ATTR_CODE)) {
            x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
        }
        check_direct_code(c, selector, a);
        check_offset(c, &d, offset, 0);
        x86_desc_touch(c, &d);
        enter_code(c, selector, &d, c->cpl, offset);
    } else if (X86_ATTR_TYPE(a) == X86_TYPE_CALL16 || X86_ATTR_TYPE(a) == X86_TYPE_CALL32) {
        jump_gate(c, selector, &d, a);
    } else if (is_task_type(X86_ATTR_TYPE(a))) {
        x86_task_transfer(c, selector, &d, X86_TASK_JMP);
    } else {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
    }
}

static void call_gate(X86Cpu *c, uint16_t selector, const X86Desc *gate, unsigned a)
{
    bool gate32 = (a & X86_TYPE_32BIT) != 0;
    unsigned size = gate32 ? 4 : 2;
    uint16_t target = gate_selector(gate);
    uint32_t offset = gate_offset(gate, gate32);
    unsigned ta, dpl;
    Frame f;
    X86Desc d;
    if (X86_ATTR_DPL(a) < c->cpl || X86_ATTR_DPL(a) < (selector & 3u)) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
    }
    x86_require_present(c, a, selector, 0);
    ta = code_target(c, target, &d, 0);
    dpl = X86_ATTR_DPL(ta);
    if (dpl > c->cpl) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(target, 0));
    }
    x86_require_present(c, ta, target, 0);
    check_offset(c, &d, offset, 0);
    if (!(ta & X86_ATTR_CONFORMING) && dpl < c->cpl) {
        /* to an inner level: the new stack gets the old one's SS:ESP and a
         * copy of the gate's parameters */
        unsigned count = gate->hi & 0x1Fu, i;
        uint16_t old_ss = c->s.seg[X86_SS].selector;
        uint32_t old_esp = c->s.regs[X86_ESP];
        tss_stack(c, dpl, &f, 0);
        frame_push(c, &f, size, old_ss);
        frame_push(c, &f, size, old_esp);
        for (i = 0; i < count; i++) {
            frame_push(c, &f, size, x86_stack_peek(c, (count - 1 - i) * size, size));
        }
        c->budget -= COST(c, call_inner) - COST(c, call) + 4 * (int64_t)count;
    } else {
        frame_current(c, &f);
        dpl = c->cpl;
        c->budget -= COST(c, call_gate) - COST(c, call);
    }
    frame_push(c, &f, size, c->s.seg[X86_CS].selector);
    frame_push(c, &f, size, c->s.eip);
    x86_desc_touch(c, &d);
    enter_code(c, target, &d, dpl, offset);
    frame_commit(c, &f);
}

void x86_far_call(X86Cpu *c, uint16_t selector, uint32_t offset, unsigned size)
{
    X86Desc d;
    unsigned a;
    Frame f;
    if (size == 2) {
        offset &= 0xFFFF;
    }
    if (c->mode != X86_MODE_PROTECTED) {
        uint32_t old_cs = c->s.seg[X86_CS].selector;
        x86_push(c, size, old_cs);
        x86_push(c, size, c->s.eip);
        far_real(c, selector, offset);
        return;
    }
    c->budget -= COST(c, call);
    if (x86_selector_null(selector)) {
        x86_fault(c, X86_EXC_GP);
    }
    x86_desc_fetch(c, selector, &d, X86_EXC_GP, 0);
    a = x86_desc_attr(&d);
    if (a & X86_ATTR_S) {
        if (!(a & X86_ATTR_CODE)) {
            x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
        }
        check_direct_code(c, selector, a);
        check_offset(c, &d, offset, 0);
        frame_current(c, &f);
        frame_push(c, &f, size, c->s.seg[X86_CS].selector);
        frame_push(c, &f, size, c->s.eip);
        x86_desc_touch(c, &d);
        enter_code(c, selector, &d, c->cpl, offset);
        frame_commit(c, &f);
    } else if (X86_ATTR_TYPE(a) == X86_TYPE_CALL16 || X86_ATTR_TYPE(a) == X86_TYPE_CALL32) {
        call_gate(c, selector, &d, a);
    } else if (is_task_type(X86_ATTR_TYPE(a))) {
        x86_task_transfer(c, selector, &d, X86_TASK_CALL);
    } else {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
    }
}

/* ---- RETF and IRET ---------------------------------------------------------- */

/* The code segment of a return to privilege level RPL (>= CPL). */
static void check_return_code(X86Cpu *c, uint16_t selector, X86Desc *d)
{
    unsigned rpl = selector & 3u, a;
    if (x86_selector_null(selector)) {
        x86_fault(c, X86_EXC_GP);
    }
    x86_desc_fetch(c, selector, d, X86_EXC_GP, 0);
    a = x86_desc_attr(d);
    if ((a & (X86_ATTR_S | X86_ATTR_CODE)) != (X86_ATTR_S | X86_ATTR_CODE) || rpl < c->cpl ||
        ((a & X86_ATTR_CONFORMING) ? X86_ATTR_DPL(a) > rpl : X86_ATTR_DPL(a) != rpl)) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
    }
    x86_require_present(c, a, selector, 0);
}

/* The outer stack a return to level `rpl` pops at `depth` bytes: SS:ESP. */
static void outer_stack(X86Cpu *c, unsigned depth, unsigned size, unsigned rpl, Frame *f)
{
    uint32_t esp = x86_stack_peek(c, depth, size);
    uint16_t ss = (uint16_t)x86_stack_peek(c, depth + size, 2);
    X86Desc d;
    x86_check_stack(c, ss, rpl, &d, X86_EXC_GP, 0);
    x86_desc_touch(c, &d);
    x86_segment_from_desc(&f->ss, ss, &d);
    range_of(&f->ss, X86_MODE_PROTECTED, &f->range);
    f->esp = (f->ss.attr & X86_SEG_ATTR_BIG) ? esp
                                             : (c->s.regs[X86_ESP] & 0xFFFF0000u) | (esp & 0xFFFF);
    f->error = 0;
    f->user = rpl == 3;
}

/* Releases `bytes` of the stack in `f` (RETF n on the outer stack). */
static void frame_release(Frame *f, uint32_t bytes)
{
    if (f->ss.attr & X86_SEG_ATTR_BIG) {
        f->esp += bytes;
    } else {
        f->esp = (f->esp & 0xFFFF0000u) | ((f->esp + bytes) & 0xFFFF);
    }
}

void x86_far_return(X86Cpu *c, unsigned size, uint32_t release)
{
    uint32_t offset = x86_stack_peek(c, 0, size);
    uint16_t selector = (uint16_t)x86_stack_peek(c, size, 2);
    unsigned rpl = selector & 3u;
    X86Desc d;
    Frame f;
    if (c->mode != X86_MODE_PROTECTED) {
        far_real(c, selector, offset);
        x86_stack_drop(c, size * 2 + release);
        return;
    }
    c->budget -= COST(c, return_);
    check_return_code(c, selector, &d);
    if (rpl == c->cpl) {
        check_offset(c, &d, offset, 0);
        x86_desc_touch(c, &d);
        enter_code(c, selector, &d, rpl, offset);
        x86_stack_drop(c, size * 2 + release);
        return;
    }
    outer_stack(c, size * 2 + release, size, rpl, &f);
    frame_release(&f, release);
    check_offset(c, &d, offset, 0);
    x86_desc_touch(c, &d);
    c->budget -= COST(c, return_outer) - COST(c, return_);
    enter_code(c, selector, &d, rpl, offset);
    frame_commit(c, &f);
    drop_inner_segments(c);
}

/* The flags IRET (`iret`) or POPF may change at the current privilege. */
static uint32_t flags_mask(const X86Cpu *c, unsigned size, bool iret)
{
    uint32_t mask;
    switch (c->mode) {
    case X86_MODE_REAL:
        mask = FLAGS_REAL;
        break;
    case X86_MODE_V86:
        mask = FLAGS_PROTECTED | X86_FLAG_IF;   /* IOPL is 3 here and stays */
        break;
    default:
        mask = FLAGS_PROTECTED;
        mask |= c->cpl == 0 ? X86_FLAG_IOPL : 0;
        mask |= c->cpl <= x86_iopl(c) ? X86_FLAG_IF : 0;
        break;
    }
    if (size == 2) {
        return mask & 0xFFFF;
    }
    mask |= c->model->flags;
    return iret ? mask | X86_FLAG_RF : mask;
}

uint32_t x86_popf_mask(X86Cpu *c, unsigned size)
{
    if (c->mode == X86_MODE_V86 && x86_iopl(c) < 3) {
        x86_fault(c, X86_EXC_GP);
    }
    return flags_mask(c, size, false);
}

/* IRET from level 0 to a V86 program: EIP, CS, EFLAGS, then ESP, SS,
 * ES, DS, FS and GS, all 32 bits. */
static void return_to_v86(X86Cpu *c, uint32_t offset, uint16_t selector, uint32_t flags)
{
    static const uint8_t SEGS[] = { X86_SS, X86_ES, X86_DS, X86_FS, X86_GS };
    uint16_t sel[CORE_ARRAY_COUNT(SEGS)];
    uint32_t esp = x86_stack_peek(c, 12, 4);
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(SEGS); i++) {
        sel[i] = (uint16_t)x86_stack_peek(c, 16 + 4 * (unsigned)i, 2);
    }
    if (offset > 0xFFFF) {
        x86_fault(c, X86_EXC_GP);
    }
    c->budget -= COST(c, iret_v86) - COST(c, iret);
    x86_flags_set(c, flags, FLAGS_REAL | X86_FLAG_RF | X86_FLAG_VM | c->model->flags);
    x86_segment_v86(&c->s.seg[X86_CS], selector);
    for (i = 0; i < CORE_ARRAY_COUNT(SEGS); i++) {
        x86_segment_v86(&c->s.seg[SEGS[i]], sel[i]);
    }
    x86_mode_update(c);   /* V86 mode, level 3, and the ranges of the new registers */
    c->s.regs[X86_ESP] = esp;
    c->s.eip = offset;
}

void x86_iret(X86Cpu *c, unsigned size)
{
    uint32_t offset = x86_stack_peek(c, 0, size);
    uint16_t selector = (uint16_t)x86_stack_peek(c, size, 2);
    uint32_t flags = x86_stack_peek(c, size * 2, size);
    uint32_t mask;
    unsigned rpl = selector & 3u;
    X86Desc d;
    Frame f;
    if (c->mode != X86_MODE_PROTECTED) {
        if (c->mode == X86_MODE_V86 && x86_iopl(c) < 3) {
            x86_fault(c, X86_EXC_GP);
        }
        mask = flags_mask(c, size, true);
        far_real(c, selector, offset & x86_mask(size));
        x86_stack_drop(c, size * 3);
        x86_flags_set(c, flags, mask);
        return;
    }
    if (c->s.eflags & X86_FLAG_NT) {
        x86_task_return(c);   /* to the task that called this one */
        return;
    }
    c->budget -= COST(c, iret);
    if (size == 4 && (flags & X86_FLAG_VM) && c->cpl == 0) {
        return_to_v86(c, offset, selector, flags);
        return;
    }
    mask = flags_mask(c, size, true);   /* by the level returned from */
    check_return_code(c, selector, &d);
    if (rpl == c->cpl) {
        check_offset(c, &d, offset, 0);
        x86_desc_touch(c, &d);
        enter_code(c, selector, &d, rpl, offset);
        x86_stack_drop(c, size * 3);
        x86_flags_set(c, flags, mask);
        return;
    }
    outer_stack(c, size * 3, size, rpl, &f);
    check_offset(c, &d, offset, 0);
    x86_desc_touch(c, &d);
    c->budget -= COST(c, iret_outer) - COST(c, iret);
    enter_code(c, selector, &d, rpl, offset);
    frame_commit(c, &f);
    x86_flags_set(c, flags, mask);
    drop_inner_segments(c);
}

/* ---- Interrupts and exceptions ----------------------------------------------- */

static bool has_error_code(unsigned vector)
{
    return vector == X86_EXC_DF || (vector >= X86_EXC_TS && vector <= X86_EXC_PF) ||
           vector == X86_EXC_AC;   /* 486 */
}

/* Real mode: through the interrupt vector table. */
static void interrupt_real(X86Cpu *c, unsigned vector, uint32_t return_eip)
{
    uint32_t entry = vector * 4u;
    uint32_t flags = x86_flags_get(c);
    uint32_t target;
    if (entry + 3 > c->s.idtr.limit) {
        x86_fault(c, X86_EXC_GP);
    }
    target = x86_linear_read(c, c->s.idtr.base + entry, 4);
    x86_push(c, 2, flags);
    x86_push(c, 2, c->s.seg[X86_CS].selector);
    x86_push(c, 2, return_eip);
    c->s.eflags &= ~(X86_FLAG_IF | X86_FLAG_TF);
    x86_load_segment_real(c, X86_CS, (uint16_t)(target >> 16));
    c->s.eip = target & 0xFFFF;
}

/* Protected and V86 mode: through an interrupt or trap gate of the IDT. */
static void interrupt_protected(X86Cpu *c, unsigned vector, uint32_t return_eip, unsigned kind,
                                uint32_t error)
{
    uint32_t ext = kind != X86_INT_SOFTWARE ? 1 : 0;
    uint32_t idt_error = vector * 8 + 2 + ext;
    bool from_v86 = c->mode == X86_MODE_V86;
    unsigned a, type, ta, dpl, size;
    uint16_t target;
    uint32_t offset, flags;
    X86Desc gate, d;
    Frame f;
    if (kind == X86_INT_SOFTWARE && from_v86 && x86_iopl(c) < 3) {
        x86_fault(c, X86_EXC_GP);
    }
    if (vector * 8 + 7 > c->s.idtr.limit) {
        x86_fault_code(c, X86_EXC_GP, idt_error);
    }
    gate.at = c->s.idtr.base + vector * 8;
    gate.lo = x86_system_read(c, gate.at, 4);
    gate.hi = x86_system_read(c, gate.at + 4, 4);
    a = x86_desc_attr(&gate);
    type = X86_ATTR_TYPE(a);
    if (type >= 16 || !((IDT_GATE_TYPES >> type) & 1u)) {
        x86_fault_code(c, X86_EXC_GP, idt_error);
    }
    if (kind == X86_INT_SOFTWARE && X86_ATTR_DPL(a) < c->cpl) {
        x86_fault_code(c, X86_EXC_GP, vector * 8 + 2);
    }
    if (!(a & X86_ATTR_P)) {
        x86_fault_code(c, X86_EXC_NP, idt_error);
    }
    if (type == X86_TYPE_TASK) {
        x86_task_gate_interrupt(c, &gate, return_eip,
                                kind == X86_INT_EXCEPTION && has_error_code(vector), error, ext);
        return;
    }
    size = (type & X86_TYPE_32BIT) ? 4 : 2;
    target = gate_selector(&gate);
    offset = gate_offset(&gate, size == 4);
    ta = code_target(c, target, &d, ext);
    dpl = X86_ATTR_DPL(ta);
    if (dpl > c->cpl) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(target, ext));
    }
    x86_require_present(c, ta, target, ext);
    check_offset(c, &d, offset, ext);
    flags = x86_flags_get(c);
    if (!(ta & X86_ATTR_CONFORMING) && dpl < c->cpl) {
        uint16_t old_ss = c->s.seg[X86_SS].selector;
        uint32_t old_esp = c->s.regs[X86_ESP];
        if (from_v86 && dpl != 0) {
            x86_fault_code(c, X86_EXC_GP, x86_selector_error(target, ext));
        }
        tss_stack(c, dpl, &f, ext);
        if (from_v86) {
            frame_push(c, &f, size, c->s.seg[X86_GS].selector);
            frame_push(c, &f, size, c->s.seg[X86_FS].selector);
            frame_push(c, &f, size, c->s.seg[X86_DS].selector);
            frame_push(c, &f, size, c->s.seg[X86_ES].selector);
            c->budget -= COST(c, interrupt_v86) - COST(c, interrupt);
        } else {
            c->budget -= COST(c, interrupt_inner) - COST(c, interrupt);
        }
        frame_push(c, &f, size, old_ss);
        frame_push(c, &f, size, old_esp);
    } else {
        if (from_v86) {
            x86_fault_code(c, X86_EXC_GP, x86_selector_error(target, ext));
        }
        frame_current(c, &f);
        dpl = c->cpl;
    }
    frame_push(c, &f, size, flags);
    frame_push(c, &f, size, c->s.seg[X86_CS].selector);
    frame_push(c, &f, size, return_eip);
    if (kind == X86_INT_EXCEPTION && has_error_code(vector)) {
        frame_push(c, &f, size, error);
    }
    x86_desc_touch(c, &d);
    c->budget -= COST(c, interrupt);
    /* Commit: flags first (leaving V86 mode), then the registers. */
    flags &= ~(X86_FLAG_TF | X86_FLAG_NT | X86_FLAG_RF | X86_FLAG_VM);
    if (!(type & 1)) {
        flags &= ~X86_FLAG_IF;   /* an interrupt gate; a trap gate keeps IF */
    }
    c->s.eflags = flags;
    if (from_v86) {
        x86_segment_null(&c->s.seg[X86_ES], 0);
        x86_segment_null(&c->s.seg[X86_DS], 0);
        x86_segment_null(&c->s.seg[X86_FS], 0);
        x86_segment_null(&c->s.seg[X86_GS], 0);
        x86_mode_update(c);
    }
    enter_code(c, target, &d, dpl, offset);
    frame_commit(c, &f);
}

void x86_interrupt(X86Cpu *c, unsigned vector, uint32_t return_eip, unsigned kind,
                   uint32_t error)
{
    c->queue_active = false;
    c->last_vector = (uint8_t)vector;
    c->last_kind = (uint8_t)kind;
    if (c->mode == X86_MODE_REAL) {
        interrupt_real(c, vector, return_eip);
    } else {
        interrupt_protected(c, vector, return_eip, kind, error);
    }
    if (CORE_UNLIKELY(c->watching_vectors) && kind != X86_INT_SOFTWARE) {
        x86_interrupt_entered(c, vector);
    }
}

/* ---- Ports ------------------------------------------------------------------- */

void x86_check_io_bitmap(X86Cpu *c, uint32_t port, unsigned size)
{
    const X86Segment *tr = &c->s.task;
    uint32_t at, bits;
    if (!(tr->attr & X86_TYPE_32BIT) || !(tr->attr & X86_ATTR_P) || tr->limit < 0x67) {
        x86_fault(c, X86_EXC_GP);   /* a 286 TSS has no bitmap */
    }
    at = x86_system_read(c, tr->base + 0x66, 2) + port / 8;
    if (at + 1 > tr->limit) {
        x86_fault(c, X86_EXC_GP);
    }
    bits = x86_system_read(c, tr->base + at, 2);
    if ((bits >> (port & 7)) & ((1u << size) - 1)) {
        x86_fault(c, X86_EXC_GP);
    }
}

/* ---- LAR, LSL, VERR, VERW --------------------------------------------------- */

/* System types LAR accepts (TSS, LDT, gates other than interrupt and trap),
 * and those LSL accepts (TSS and LDT), as bit masks by type. */
#define LAR_SYSTEM_TYPES 0x1A3Eu   /* 1 2 3 4 5 9 B C */
#define LSL_SYSTEM_TYPES 0x0A0Eu   /* 1 2 3 9 B */

/* The descriptor of `selector` if its privilege lets the program see it
 * (conforming code always: DPL >= CPL and RPL otherwise). */
static bool examine(X86Cpu *c, uint16_t selector, X86Desc *d, unsigned *attr)
{
    unsigned a;
    if (x86_selector_null(selector) || !x86_desc_read(c, selector, d)) {
        return false;
    }
    a = x86_desc_attr(d);
    *attr = a;
    if (x86_attr_conforming_code(a)) {
        return true;
    }
    return X86_ATTR_DPL(a) >= c->cpl && X86_ATTR_DPL(a) >= (selector & 3u);
}

bool x86_load_access_rights(X86Cpu *c, uint16_t selector, uint32_t *rights)
{
    unsigned a;
    X86Desc d;
    if (!examine(c, selector, &d, &a) ||
        (!(a & X86_ATTR_S) && !((LAR_SYSTEM_TYPES >> X86_ATTR_TYPE(a)) & 1u))) {
        return false;
    }
    *rights = d.hi & 0x00F0FF00u;
    return true;
}

bool x86_load_limit(X86Cpu *c, uint16_t selector, uint32_t *limit)
{
    unsigned a;
    X86Desc d;
    if (!examine(c, selector, &d, &a) ||
        (!(a & X86_ATTR_S) && !((LSL_SYSTEM_TYPES >> X86_ATTR_TYPE(a)) & 1u))) {
        return false;
    }
    *limit = x86_desc_limit(&d);
    return true;
}

bool x86_verify(X86Cpu *c, uint16_t selector, bool write)
{
    unsigned a;
    X86Desc d;
    if (!examine(c, selector, &d, &a) || !(a & X86_ATTR_S)) {
        return false;
    }
    if (write) {
        return (a & (X86_ATTR_CODE | X86_ATTR_WRITABLE)) == X86_ATTR_WRITABLE;
    }
    return (a & (X86_ATTR_CODE | X86_ATTR_READABLE)) != X86_ATTR_CODE;
}

/* ---- LLDT, LTR and CR0 -------------------------------------------------------- */

void x86_load_ldt(X86Cpu *c, uint16_t selector)
{
    X86Desc d;
    unsigned a;
    x86_require_cpl0(c);
    if (x86_selector_null(selector)) {
        x86_segment_null(&c->s.ldtr, selector);
        return;
    }
    if (selector & 4) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
    }
    x86_desc_fetch(c, selector, &d, X86_EXC_GP, 0);
    a = x86_desc_attr(&d);
    if (X86_ATTR_TYPE(a) != X86_TYPE_LDT) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
    }
    x86_require_present(c, a, selector, 0);
    x86_segment_from_desc(&c->s.ldtr, selector, &d);
}

void x86_load_task_register(X86Cpu *c, uint16_t selector)
{
    X86Desc d;
    unsigned a;
    x86_require_cpl0(c);
    if (x86_selector_null(selector)) {
        x86_fault(c, X86_EXC_GP);
    }
    if (selector & 4) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
    }
    x86_desc_fetch(c, selector, &d, X86_EXC_GP, 0);
    a = x86_desc_attr(&d);
    if (X86_ATTR_TYPE(a) != X86_TYPE_TSS16 && X86_ATTR_TYPE(a) != X86_TYPE_TSS32) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
    }
    x86_require_present(c, a, selector, 0);
    d.hi |= 0x200u;   /* busy */
    x86_system_write(c, d.at + 5, 1, (d.hi >> 8) & 0xFFu);
    x86_segment_from_desc(&c->s.task, selector, &d);
}

void x86_write_cr0(X86Cpu *c, uint32_t value)
{
    uint32_t old = c->s.cr[0];
    if ((value & X86_CR0_PG) && !(value & X86_CR0_PE)) {
        x86_fault(c, X86_EXC_GP);
    }
    if ((value & (X86_CR0_NW | X86_CR0_CD)) == X86_CR0_NW &&
        (c->model->cr0_writable & X86_CR0_NW)) {
        x86_fault(c, X86_EXC_GP);   /* 486: write-back without the cache disabled */
    }
    /* the model's bits (ET is writable on the 386, always set on the 486) */
    value = (value & c->model->cr0_writable) | (old & ~c->model->cr0_writable) |
            c->model->cr0_fixed;
    c->s.cr[0] = value;
    if ((old ^ value) & X86_CR0_PE) {
        x86_mode_update(c);
    }
    if ((old ^ value) & X86_CR0_WP) {
        x86_tlb_flush(c);   /* write tags of levels 0-2 */
    }
    if ((old ^ value) & X86_CR0_AM) {
        x86_tlb_select(c);
    }
    x86_paging_update(c);
}

void x86_paging_update(X86Cpu *c)
{
    bool paging = (c->s.cr[0] & X86_CR0_PG) != 0;
    if (paging != c->paging) {
        c->paging = paging;
        x86_tlb_flush(c);
        if (paging) {
            x86_cache_flush(c->cache);   /* blocks built without it may span pages */
        }
    }
}
