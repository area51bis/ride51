/*
 * emu/x86/x86_task.c - Task switches (07 §2; Intel 386 DX Programmer's
 * Reference, chapter 7).
 *
 * A switch saves the running task's registers in its TSS, marks the TSSs
 * busy or free as the cause asks (JMP frees the old one; CALL, INT and
 * exceptions keep it busy and link the new one back to it, with NT set;
 * IRET with NT frees the old one and returns along the link), loads TR,
 * sets CR0.TS and loads the new task's state: CR3 (32-bit TSS), the LDT,
 * EFLAGS, EIP, the general registers and the segment registers. Checks
 * that fail before the state is saved fault in the old task; those of the
 * new task's segments fault in the new task (its registers are already
 * there), as on the 386. 16-bit TSSs (the 286's) hold 16-bit registers,
 * no FS, GS or CR3.
 */
#include "emu/x86/x86_internal.h"

/* Where a TSS keeps each part of a task. */
typedef struct TssLayout {
    uint8_t width;        /* of registers and selectors: 2 or 4 */
    uint8_t eip;
    uint8_t eflags;
    uint8_t regs;         /* EAX, then ECX ... EDI, `width` apart */
    uint8_t segs;         /* ES, CS, SS, DS, FS, GS, `width` apart */
    uint8_t seg_count;
    uint8_t ldt;
    uint8_t cr3;          /* 0: none */
    uint8_t trap;         /* the T bit's word, 0: none */
    uint8_t min_limit;
} TssLayout;

static const TssLayout TSS32 = { 4, 0x20, 0x24, 0x28, 0x48, 6, 0x60, 0x1C, 0x64, 0x67 };
static const TssLayout TSS16 = { 2, 0x0E, 0x10, 0x12, 0x22, 4, 0x2A, 0, 0, 0x2B };

/* Cycles of a task switch beyond those of the instruction (Intel's 386
 * table: about 300 for JMP, CALL, INT or IRET through a TSS or gate). */

/* The state of a task as its TSS holds it. */
typedef struct TaskState {
    uint32_t eip, eflags, cr3;
    uint32_t regs[8];
    uint16_t segs[X86_SEG_COUNT];
    uint16_t ldt;
    bool     trap;
} TaskState;

static const TssLayout *layout_of(unsigned attr)
{
    return (attr & X86_TYPE_32BIT) ? &TSS32 : &TSS16;
}

static void read_state(X86Cpu *c, uint32_t base, const TssLayout *l, TaskState *t)
{
    unsigned i;
    t->eip = x86_system_read(c, base + l->eip, l->width);
    t->eflags = x86_system_read(c, base + l->eflags, l->width);
    for (i = 0; i < 8; i++) {
        t->regs[i] = x86_system_read(c, base + l->regs + i * l->width, l->width);
    }
    for (i = 0; i < X86_SEG_COUNT; i++) {
        t->segs[i] = i < l->seg_count
                         ? (uint16_t)x86_system_read(c, base + l->segs + i * l->width, 2)
                         : 0;
    }
    t->ldt = (uint16_t)x86_system_read(c, base + l->ldt, 2);
    t->cr3 = l->cr3 != 0 ? x86_system_read(c, base + l->cr3, 4) : 0;
    t->trap = l->trap != 0 && (x86_system_read(c, base + l->trap, 2) & 1);
}

/* Saves the running task in the TSS of TR (`eip` the address it goes on at). */
static void save_state(X86Cpu *c, uint32_t eip, uint32_t eflags)
{
    const X86Segment *tr = &c->s.task;
    const TssLayout *l = layout_of(tr->attr);
    unsigned i;
    x86_system_write(c, tr->base + l->eip, l->width, eip);
    x86_system_write(c, tr->base + l->eflags, l->width, eflags);
    for (i = 0; i < 8; i++) {
        x86_system_write(c, tr->base + l->regs + i * l->width, l->width, c->s.regs[i]);
    }
    for (i = 0; i < l->seg_count; i++) {
        x86_system_write(c, tr->base + l->segs + i * l->width, 2, c->s.seg[i].selector);
    }
}

/* Sets or clears the busy bit of the TSS descriptor `d`. */
static void set_busy(X86Cpu *c, X86Desc *d, bool busy)
{
    d->hi = busy ? d->hi | (X86_TYPE_BUSY << 8) : d->hi & ~(X86_TYPE_BUSY << 8);
    x86_system_write(c, d->at + 5, 1, (d->hi >> 8) & 0xFFu);
}

/* The new task's code segment: #TS unless it is code its RPL may run
 * (nonconforming: DPL = RPL; conforming: DPL <= RPL), #NP if absent. */
static void load_task_code(X86Cpu *c, uint16_t selector)
{
    unsigned a, rpl = selector & 3u;
    X86Desc d;
    if (x86_selector_null(selector)) {
        x86_fault(c, X86_EXC_TS);
    }
    x86_desc_fetch(c, selector, &d, X86_EXC_TS, 0);
    a = x86_desc_attr(&d);
    if ((a & (X86_ATTR_S | X86_ATTR_CODE)) != (X86_ATTR_S | X86_ATTR_CODE) ||
        (x86_attr_conforming_code(a) ? X86_ATTR_DPL(a) > rpl : X86_ATTR_DPL(a) != rpl)) {
        x86_fault_code(c, X86_EXC_TS, x86_selector_error(selector, 0));
    }
    x86_require_present(c, a, selector, 0);
    x86_desc_touch(c, &d);
    x86_segment_from_desc(&c->s.seg[X86_CS], selector, &d);
    if (CORE_UNLIKELY(c->watching_mode)) {
        x86_code_entered(c);
    }
    x86_segment_update(c, X86_CS);
}

static void load_task_ldt(X86Cpu *c, uint16_t selector)
{
    X86Desc d;
    if (x86_selector_null(selector)) {
        x86_segment_null(&c->s.ldtr, selector);
        return;
    }
    if ((selector & 4) || !x86_desc_read(c, selector, &d) ||
        X86_ATTR_TYPE(x86_desc_attr(&d)) != X86_TYPE_LDT) {
        x86_fault_code(c, X86_EXC_TS, x86_selector_error(selector, 0));
    }
    x86_require_present(c, x86_desc_attr(&d), selector, 0);
    x86_segment_from_desc(&c->s.ldtr, selector, &d);
}

/* Loads the new task's LDT and segment registers, checked in the new
 * task: its selectors are in place (null caches) before any can fault. */
static void load_task_segments(X86Cpu *c, const TaskState *t)
{
    static const uint8_t DATA[] = { X86_ES, X86_DS, X86_FS, X86_GS };
    unsigned i;
    X86Desc d;
    for (i = 0; i < X86_SEG_COUNT; i++) {
        x86_segment_null(&c->s.seg[i], t->segs[i]);
    }
    x86_segment_null(&c->s.ldtr, t->ldt);
    x86_mode_update(c);   /* the new task's mode (VM in its EFLAGS) */
    if (c->mode == X86_MODE_V86) {
        for (i = 0; i < X86_SEG_COUNT; i++) {
            x86_segment_v86(&c->s.seg[i], t->segs[i]);
        }
        x86_mode_update(c);
        load_task_ldt(c, t->ldt);
        return;
    }
    load_task_ldt(c, t->ldt);
    load_task_code(c, t->segs[X86_CS]);
    x86_check_stack(c, t->segs[X86_SS], c->cpl, &d, X86_EXC_TS, 0);
    x86_desc_touch(c, &d);
    x86_segment_from_desc(&c->s.seg[X86_SS], t->segs[X86_SS], &d);
    x86_segment_update(c, X86_SS);
    for (i = 0; i < CORE_ARRAY_COUNT(DATA); i++) {
        x86_load_data_segment(c, DATA[i], t->segs[DATA[i]], X86_EXC_TS);
    }
}

/* Switches to the TSS `selector` (descriptor `d`, already checked) for
 * `kind`; the old task goes on at `return_eip`. An exception through a task
 * gate pushes its error code on the new task's stack. */
static void task_switch(X86Cpu *c, uint16_t selector, X86Desc *d, unsigned kind,
                        uint32_t return_eip, bool push_error, uint32_t error, uint32_t ext)
{
    unsigned a = x86_desc_attr(d);
    const TssLayout *to = layout_of(a);
    const TssLayout *from = layout_of(c->s.task.attr);
    uint32_t base = x86_desc_base(d), flags;
    unsigned i;
    TaskState t;
    X86Desc old;
    if (x86_desc_limit(d) < to->min_limit) {
        x86_fault_code(c, X86_EXC_TS, x86_selector_error(selector, ext));
    }
    if (!x86_desc_read(c, c->s.task.selector, &old)) {
        x86_fault_code(c, X86_EXC_TS, x86_selector_error(c->s.task.selector, ext));
    }
    c->budget -= c->model->costs.task_switch;
    read_state(c, base, to, &t);
    /* the old task */
    flags = x86_flags_get(c);
    if (kind == X86_TASK_IRET) {
        flags &= ~X86_FLAG_NT;   /* it is left, not nested in */
    }
    save_state(c, return_eip, from->width == 2 ? flags & 0xFFFF : flags);
    if (kind == X86_TASK_JMP || kind == X86_TASK_IRET) {
        set_busy(c, &old, false);
    }
    if (kind == X86_TASK_CALL || kind == X86_TASK_INT) {
        x86_system_write(c, base, 2, c->s.task.selector);   /* the link back */
        t.eflags |= X86_FLAG_NT;
    }
    if (kind != X86_TASK_IRET) {
        set_busy(c, d, true);
    }
    /* the new task: from here faults belong to it */
    x86_segment_from_desc(&c->s.task, selector, d);
    c->s.cr[0] |= 0x8u;   /* TS: the 387's state belongs to the old task */
    if (to->cr3 != 0) {
        x86_write_cr3(c, t.cr3);
    }
    for (i = 0; i < 8; i++) {
        c->s.regs[i] = to->width == 4 ? t.regs[i]
                                      : (c->s.regs[i] & 0xFFFF0000u) | (t.regs[i] & 0xFFFF);
    }
    x86_flags_set(c, t.eflags, X86_FLAG_VM | X86_FLAG_RF | 0x7FD5u | c->model->flags);   /* all */
    c->s.eip = t.eip;
    c->cpl = (c->s.eflags & X86_FLAG_VM) ? 3 : (uint8_t)(t.segs[X86_CS] & 3u);
    c->start_eip = c->s.eip;
    c->start_esp = c->s.regs[X86_ESP];
    c->queue_active = false;
    load_task_segments(c, &t);
    if (c->s.eip > c->s.seg[X86_CS].limit) {
        x86_fault(c, X86_EXC_GP);
    }
    if (push_error) {
        x86_push(c, to->width, error);
    }
    if (t.trap) {
        x86_interrupt(c, X86_EXC_DB, c->s.eip, X86_INT_EXCEPTION, 0);
    }
}

/* The TSS a task gate or a JMP/CALL names: an available TSS in the GDT,
 * else #GP (or #NP if absent) with its selector. */
static void available_tss(X86Cpu *c, uint16_t selector, X86Desc *d, uint32_t ext)
{
    unsigned type;
    if ((selector & 4) || !x86_desc_read(c, selector, d)) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, ext));
    }
    type = X86_ATTR_TYPE(x86_desc_attr(d));
    if (type != X86_TYPE_TSS16 && type != X86_TYPE_TSS32) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, ext));
    }
    x86_require_present(c, x86_desc_attr(d), selector, ext);
}

void x86_task_transfer(X86Cpu *c, uint16_t selector, X86Desc *d, unsigned kind)
{
    unsigned a = x86_desc_attr(d);
    uint16_t tss = selector;
    X86Desc target;
    if (X86_ATTR_DPL(a) < c->cpl || X86_ATTR_DPL(a) < (selector & 3u)) {
        x86_fault_code(c, X86_EXC_GP, x86_selector_error(selector, 0));
    }
    x86_require_present(c, a, selector, 0);
    if (X86_ATTR_TYPE(a) == X86_TYPE_TASK) {
        tss = (uint16_t)(d->lo >> 16);
        available_tss(c, tss, &target, 0);
        d = &target;
    }
    task_switch(c, tss, d, kind, c->s.eip, false, 0, 0);
}

void x86_task_gate_interrupt(X86Cpu *c, const X86Desc *gate, uint32_t return_eip,
                             bool push_error, uint32_t error, uint32_t ext)
{
    uint16_t tss = (uint16_t)(gate->lo >> 16);
    X86Desc d;
    available_tss(c, tss, &d, ext);
    task_switch(c, tss, &d, X86_TASK_INT, return_eip, push_error, error, ext);
}

void x86_task_return(X86Cpu *c)
{
    uint16_t link = (uint16_t)x86_system_read(c, c->s.task.base, 2);
    unsigned type;
    X86Desc d;
    if ((link & 4) || !x86_desc_read(c, link, &d)) {
        x86_fault_code(c, X86_EXC_TS, x86_selector_error(link, 0));
    }
    type = X86_ATTR_TYPE(x86_desc_attr(&d));
    if (type != X86_TYPE_TSS16_BUSY && type != X86_TYPE_TSS32_BUSY) {
        x86_fault_code(c, X86_EXC_TS, x86_selector_error(link, 0));
    }
    x86_require_present(c, x86_desc_attr(&d), link, 0);
    task_switch(c, link, &d, X86_TASK_IRET, c->s.eip, false, 0, 0);
}
