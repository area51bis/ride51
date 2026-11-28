/*
 * emu/x86/x86_cpu.c - CPU object, run loop, interrupts and exceptions.
 *
 * The run loop takes the block of decoded instructions at CS:EIP and calls
 * their handlers in turn, checking after each one only the budget and
 * c->event, which gathers everything that needs a look between
 * instructions (INTR, HLT, the interrupt shadow, a stop, written code).
 */
#include "emu/x86/x86_internal.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "emu/x86/x86_disasm.h"

#include <stdlib.h>
#include <string.h>

/* ---- Object ------------------------------------------------------------ */

/* The memory map's observer: code written, pages protected or remapped. */
static void code_written(void *user, uint32_t address, uint32_t size)
{
    x86_cache_written(((X86Cpu *)user)->cache, address, size);
}

static void page_protected(void *user, uint32_t page)
{
    x86_tlb_protected((X86Cpu *)user, page);
}

static void memory_watched(void *user, uint32_t address, uint32_t size, bool write);

static void pages_remapped(void *user, uint32_t page, uint32_t count)
{
    CORE_UNUSED(page);
    CORE_UNUSED(count);
    x86_tlb_flush((X86Cpu *)user);
}

X86Cpu *x86_cpu_create(X86MemMap *memory, const X86Host *host)
{
    X86Cpu *c = CORE_NEW(X86Cpu);
    c->mem = memory;
    if (host != NULL) {
        c->host = *host;
    }
    c->page_count = memory->page_count;
    c->read_pages = memory->read;
    c->write_pages = memory->write;
    c->protected_pages = memory->protected_write;
    c->model = x86_model_info(X86_MODEL_386DX);
    x86_decoder_init(&c->decoder, X86_MODEL_386DX);
    c->single_block = (X86Block *)core_alloc_zero(sizeof(X86Block) + sizeof(X86Uop));
    c->cache = x86_cache_create(c);
    x86_paging_init(c);
    memory->observer.user = c;
    memory->observer.written = code_written;
    memory->observer.protected_page = page_protected;
    memory->observer.remapped = pages_remapped;
    memory->watcher.user = c;
    memory->watcher.accessed = memory_watched;
    c->trap_first = 1;
    c->trap_last = 0;
    x86_cpu_reset(c);
    return c;
}

void x86_cpu_destroy(X86Cpu *c)
{
    x86_cpu_set_watches(c, NULL, 0);
    memset(&c->mem->observer, 0, sizeof(c->mem->observer));
    memset(&c->mem->watcher, 0, sizeof(c->mem->watcher));
    x86_cache_destroy(c->cache);
    x86_paging_fini(c);
    core_free(c->single_block);
    core_free(c->breaks);
    core_free(c->watches);
    core_free(c);
}

void x86_cpu_reset(X86Cpu *c)
{
    unsigned i;
    memset(&c->s, 0, sizeof(c->s));
    memset(&c->lazy, 0, sizeof(c->lazy));
    c->lazy.size = 1;
    c->s.eflags = 0x2;
    c->fpu_present = c->fpu_wanted || c->model->fpu_inside;
    c->s.cr[0] = (c->fpu_present ? X86_CR0_ET : 0) | c->model->cr0_fixed;   /* ET: a 387 */
    x86_fpu_init_state(c);
    for (i = 0; i < X86_SEG_COUNT; i++) {
        c->s.seg[i].limit = 0xFFFF;
        c->s.seg[i].attr = 0x0093;   /* present, writable data, accessed */
    }
    c->s.seg[X86_CS].selector = 0xF000;
    c->s.seg[X86_CS].base = 0xFFFF0000u;
    c->s.seg[X86_CS].attr = 0x009B;
    c->s.eip = 0xFFF0;
    c->s.idtr.limit = 0x3FF;
    c->s.ldtr.limit = 0xFFFF;
    c->s.ldtr.attr = 0x0082;   /* a present LDT */
    c->s.task.limit = 0xFFFF;
    c->s.task.attr = 0x008B;   /* a present, busy TSS */
    c->s.regs[X86_EDX] = c->model->reset_edx;   /* family, model, stepping */
    c->a20_mask = 0xFFFFFFFFu;
    c->paging = false;
    c->intr = false;
    c->halted = false;
    c->inhibit = false;
    c->stale = false;
    c->stop = X86_STOP_NONE;
    c->resume = NULL;
    c->delivering = X86_DELIVERING_NONE;
    c->running = false;
    c->queue_active = false;
    c->queue_size = c->model->queue_size;
    c->mode = X86_MODE_REAL;
    x86_mode_update(c);
    x86_tlb_flush(c);
    x86_event_update(c);
}

void x86_cpu_set_fpu(X86Cpu *c, bool present)
{
    c->fpu_wanted = present;
    c->fpu_present = present || c->model->fpu_inside;
}

void x86_cpu_set_model(X86Cpu *c, X86Model model)
{
    if (c->model == x86_model_info(model)) {
        return;
    }
    c->model = x86_model_info(model);
    c->fpu_present = c->fpu_wanted || c->model->fpu_inside;
    x86_decoder_init(&c->decoder, model);
    x86_cache_flush(c->cache);   /* decoded with the other model's opcodes and cycles */
}

X86Model x86_cpu_model(const X86Cpu *c)
{
    return (X86Model)c->decoder.model;
}

X86State *x86_cpu_state(X86Cpu *c)
{
    c->resume = NULL;   /* the caller may move EIP */
    return &c->s;
}

const X86State *x86_cpu_state_const(const X86Cpu *c)
{
    return &c->s;
}

uint64_t x86_cpu_cycles(const X86Cpu *c)
{
    return c->running ? c->cycles + (uint64_t)(c->run_cycles - c->budget) : c->cycles;
}

void x86_cpu_limit_run(X86Cpu *c, uint64_t cycles)
{
    uint64_t now = x86_cpu_cycles(c);
    int64_t left = cycles > now ? (int64_t)(cycles - now) : 0;
    if (c->running && c->budget > left) {
        c->run_cycles -= c->budget - left;
        c->budget = left;
    }
}

void x86_cpu_set_intr(X86Cpu *c, bool asserted)
{
    c->intr = asserted;
    x86_event_update(c);
}

void x86_cpu_set_a20(X86Cpu *c, bool enabled)
{
    uint32_t mask = enabled ? 0xFFFFFFFFu : 0xFFEFFFFFu;
    if (mask != c->a20_mask) {
        c->a20_mask = mask;
        x86_tlb_flush(c);   /* and the running block may now be at another address */
        c->stale = true;
        x86_event_update(c);
        x86_cache_a20_changed(c->cache);
    }
}

bool x86_cpu_a20(const X86Cpu *c)
{
    return c->a20_mask == 0xFFFFFFFFu;
}

void x86_cpu_set_trap_range(X86Cpu *c, uint32_t first, uint32_t last)
{
    c->trap_first = first;
    c->trap_last = last;
}

bool x86_cpu_halted(const X86Cpu *c)
{
    return c->halted;
}

void x86_cpu_wake(X86Cpu *c)
{
    c->halted = false;
    x86_event_update(c);
}

void x86_cpu_halt(X86Cpu *c)
{
    c->halted = true;
    x86_event_update(c);
}

const X86CacheStats *x86_cpu_cache_stats(const X86Cpu *c)
{
    return x86_cache_stats(c->cache);
}

/* ---- Interrupts and exceptions ---------------------------------------- */

/* Not a vector: x86_stop_unsupported's way back to the run loop. */
#define FAULT_STOP 0xFFu

void x86_fault_code(X86Cpu *c, unsigned vector, uint32_t error)
{
    c->fault_vector = (uint8_t)vector;
    c->fault_error = error;
    longjmp(c->fault_jump, 1);
}

void x86_fault(X86Cpu *c, unsigned vector)
{
    x86_fault_code(c, vector, 0);
}

void x86_stop_unsupported(X86Cpu *c)
{
    x86_fault_code(c, FAULT_STOP, 0);
}

/* What entering `vector` is for the double fault rules. */
static unsigned delivery_class(unsigned vector)
{
    switch (vector) {
    case X86_EXC_DE: case X86_EXC_TS: case X86_EXC_NP: case X86_EXC_SS: case X86_EXC_GP:
        return X86_DELIVERING_CONTRIBUTORY;
    case X86_EXC_PF:
        return X86_DELIVERING_PAGE;
    case X86_EXC_DF:
        return X86_DELIVERING_DOUBLE;
    default:
        return X86_DELIVERING_BENIGN;
    }
}

/* Restores the instruction that faulted and enters its exception (or
 * stops, for x86_stop_unsupported). A fault while entering an exception
 * follows the 386's rules: a double fault, or the second fault handled
 * after the first; a fault entering a double fault shuts the CPU down. */
static void enter_fault(X86Cpu *c)
{
    unsigned vector = c->fault_vector;
    uint32_t error = c->fault_error;
    unsigned first = c->delivering, second;
    c->resume = NULL;
    c->s.eip = c->start_eip;
    c->s.regs[X86_ESP] = c->start_esp;
    c->delivering = X86_DELIVERING_NONE;
    x86_tlb_select(c);   /* a supervisor access may have faulted */
    if (vector == FAULT_STOP) {
        c->stop = X86_STOP_UNSUPPORTED;
        x86_event_update(c);
        return;
    }
    if (first == X86_DELIVERING_DOUBLE) {
        c->stop = X86_STOP_SHUTDOWN;
        x86_event_update(c);
        return;
    }
    second = delivery_class(vector);
    if ((first == X86_DELIVERING_CONTRIBUTORY && second == X86_DELIVERING_CONTRIBUTORY) ||
        (first == X86_DELIVERING_PAGE && second != X86_DELIVERING_BENIGN)) {
        vector = X86_EXC_DF;
        error = 0;
        second = X86_DELIVERING_DOUBLE;
    }
    c->delivering = (uint8_t)second;
    x86_interrupt(c, vector, c->start_eip, X86_INT_EXCEPTION, error);
    c->delivering = X86_DELIVERING_NONE;
}

/* ---- Prefetch queue --------------------------------------------------- */

void x86_queue_capture(X86Cpu *c)
{
    uint32_t next = c->s.seg[X86_CS].base + c->s.eip;   /* EIP is past the instruction */
    uint8_t bytes[X86_QUEUE_MAX];
    unsigned i;
    if (c->queue_active && c->queue_linear == next) {
        return;   /* this instruction already took the queue */
    }
    /* Bytes still in the queue stay; the rest is fetched now, before the
     * write lands (without faulting: a prefetch beyond a missing page has
     * nothing, and executing those bytes later faults through the TLB). */
    for (i = 0; i < c->queue_size; i++) {
        uint32_t at = next + i;
        bytes[i] = c->queue_active && at - c->queue_linear < c->queue_size
                       ? c->queue_bytes[at - c->queue_linear]
                       : x86_cpu_peek8(c, at);
    }
    memcpy(c->queue_bytes, bytes, c->queue_size);
    c->queue_linear = next;
    c->queue_next = next;
    c->queue_active = true;
    c->stale = true;   /* leave the block: what follows comes from the queue */
    x86_event_update(c);
}

/* Runs the instructions that start in the queue, decoding each one from it
 * (bytes past its end come from memory), until a jump, the end of the
 * queue, the budget or an event. Rare, so not cached. */
static void run_queue(X86Cpu *c, bool one)
{
    for (;;) {
        const X86Segment *cs = &c->s.seg[X86_CS];
        uint32_t eip = c->s.eip;
        uint32_t linear = cs->base + eip;
        uint32_t at = linear - c->queue_linear;
        uint32_t room, phys;
        uint8_t bytes[X86_QUEUE_MAX + X86_MAX_INSN_LENGTH];
        bool code32 = (cs->attr & X86_SEG_ATTR_BIG) != 0;
        size_t avail, known;
        X86Uop u;
        if (linear != c->queue_next || at >= c->queue_size) {
            c->queue_active = false;   /* moved elsewhere, or used up */
            return;
        }
        if (eip > cs->limit) {
            x86_fault(c, X86_EXC_GP);
        }
        c->start_eip = eip;
        c->start_esp = c->s.regs[X86_ESP];
        room = cs->limit - eip;   /* bytes after the first one */
        avail = room < X86_MAX_INSN_LENGTH - 1 ? room + 1 : X86_MAX_INSN_LENGTH;
        known = c->queue_size - at < avail ? c->queue_size - at : avail;
        memcpy(bytes, c->queue_bytes + at, known);
        avail = x86_fetch_insn(c, linear, avail, bytes, known, code32);
        phys = x86_code_phys(c, linear);
        if (c->break_count > 0 && x86_is_breakpoint(c, phys)) {
            if (!c->break_skipping || c->break_skip != phys) {
                c->stop = X86_STOP_BREAK;
                return;
            }
            c->break_skipping = false;
        }
        x86_uop_decode(c, bytes, avail, code32, &u);
        c->budget -= u.cycles;
        c->s.eip = eip + u.length;
        c->queue_next = linear + u.length;
        u.fn(c, &u);
        if ((u.flags & X86_UOP_JUMP) || c->s.eip != eip + u.length) {
            c->queue_active = false;
        }
        if (!c->queue_active || c->budget <= 0 || c->event || one) {
            return;
        }
    }
}

/* ---- Breakpoints --------------------------------------------------------- */

bool x86_is_breakpoint(const X86Cpu *c, uint32_t phys)
{
    size_t lo = 0, hi = c->break_count;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (c->breaks[mid] < phys) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < c->break_count && c->breaks[lo] == phys;
}

static int by_address(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

/* Drops the decoded code around the breakpoints of `list` that `other`
 * does not have (blocks must end before breakpoints, and blocks that did
 * for an old one may go on through it). */
static void drop_changed(X86Cpu *c, const uint32_t *list, size_t n, const uint32_t *other,
                         size_t m)
{
    size_t i, j = 0;
    for (i = 0; i < n; i++) {
        while (j < m && other[j] < list[i]) {
            j++;
        }
        if (j == m || other[j] != list[i]) {
            x86_cache_drop_page(c->cache, list[i] >> X86_PAGE_SHIFT);
        }
    }
}

void x86_cpu_set_breakpoints(X86Cpu *c, const uint32_t *physical, size_t count)
{
    uint32_t *old = c->breaks;
    size_t old_count = c->break_count;
    size_t i, n = 0;
    c->breaks = count > 0 ? (uint32_t *)core_alloc(count * sizeof(uint32_t)) : NULL;
    if (count > 0) {
        memcpy(c->breaks, physical, count * sizeof(uint32_t));
        qsort(c->breaks, count, sizeof(uint32_t), by_address);
    }
    for (i = 0; i < count; i++) {
        if (n == 0 || c->breaks[n - 1] != c->breaks[i]) {
            c->breaks[n++] = c->breaks[i];
        }
    }
    c->break_count = n;
    drop_changed(c, c->breaks, n, old, old_count);
    drop_changed(c, old, old_count, c->breaks, n);
    core_free(old);
}

X86Flow x86_cpu_flow(const X86Cpu *c, unsigned *length)
{
    const X86Segment *cs = &c->s.seg[X86_CS];
    return x86_cpu_flow_at(c, cs->base, c->s.eip, (cs->attr & X86_SEG_ATTR_BIG) != 0, length);
}

X86Flow x86_cpu_flow_at(const X86Cpu *c, uint32_t base, uint32_t eip, bool code32,
                        unsigned *length)
{
    uint8_t bytes[X86_MAX_INSN_LENGTH];
    X86Insn in;
    size_t i;
    unsigned op;
    for (i = 0; i < sizeof(bytes); i++) {
        bytes[i] = x86_cpu_peek8(c, base + eip + (uint32_t)i);
    }
    *length = 0;
    if (x86_decode(&c->decoder, bytes, sizeof(bytes), code32, &in) != X86_DECODE_OK) {
        return X86_FLOW_NEXT;
    }
    *length = in.length;
    op = in.op;
    if (op == 0xE8 || op == 0x9A || (op == 0xFF && (in.reg == 2 || in.reg == 3)) ||
        op == 0xCC || op == 0xCD || op == 0xCE ||
        ((in.prefixes & (X86_PREFIX_REP | X86_PREFIX_REPNE)) &&
         ((op >= 0xA4 && op <= 0xA7) || (op >= 0xAA && op <= 0xAF) ||
          (op >= 0x6C && op <= 0x6F)))) {
        return X86_FLOW_CALL;
    }
    if (op == 0xC2 || op == 0xC3 || op == 0xCA || op == 0xCB || op == 0xCF) {
        return X86_FLOW_RETURN;
    }
    return X86_FLOW_NEXT;
}

size_t x86_cpu_disassemble(const X86Cpu *c, uint32_t base, uint32_t eip, bool code32,
                           char *out, size_t out_size)
{
    uint8_t bytes[X86_MAX_INSN_LENGTH];
    size_t i;
    for (i = 0; i < sizeof(bytes); i++) {
        bytes[i] = x86_cpu_peek8(c, base + eip + (uint32_t)i);
    }
    return x86_disasm(&c->decoder, bytes, sizeof(bytes), code32, eip, out, out_size);
}

uint64_t x86_cpu_interrupts(const X86Cpu *c)
{
    return c->interrupts;
}

void x86_cpu_skip_breakpoint(X86Cpu *c)
{
    c->break_skipping = x86_probe(c, c->s.seg[X86_CS].base + c->s.eip, &c->break_skip);
    c->int_skip = c->s.seg[X86_CS].base + c->s.eip;
    c->int_skipping = c->watching_vectors;
}

/* ---- Watches ------------------------------------------------------------- */

/* The pages of the memory watches of `list` get the watcher (or lose it: `on` false). */
static void watch_pages(X86Cpu *c, const X86Watch *list, size_t count, bool on)
{
    size_t i;
    for (i = 0; i < count; i++) {
        uint32_t page;
        if (list[i].kind != X86_WATCH_MEMORY) {
            continue;
        }
        for (page = list[i].first >> X86_PAGE_SHIFT; page <= list[i].last >> X86_PAGE_SHIFT &&
                                                     page < c->mem->page_count;
             page++) {
            unsigned now = on ? c->mem->watch[page] | list[i].access : 0;
            x86_memmap_watch(c->mem, page, now);
        }
    }
}

void x86_cpu_set_watches(X86Cpu *c, const X86Watch *list, size_t count)
{
    size_t i;
    unsigned v;
    watch_pages(c, c->watches, c->watch_count, false);
    core_free(c->watches);
    c->watches = count > 0 ? (X86Watch *)core_alloc(count * sizeof(X86Watch)) : NULL;
    if (count > 0) {
        memcpy(c->watches, list, count * sizeof(X86Watch));
    }
    c->watch_count = count;
    c->watch_ports = false;
    c->watching_vectors = false;
    c->watching_mode = false;
    memset(c->watch_vectors, 0, sizeof(c->watch_vectors));
    for (i = 0; i < count; i++) {
        c->watch_ports = c->watch_ports || list[i].kind == X86_WATCH_PORT;
        c->watching_mode = c->watching_mode || list[i].kind == X86_WATCH_MODE;
        for (v = list[i].first; list[i].kind == X86_WATCH_INTERRUPT && v <= list[i].last &&
                                v < 256;
             v++) {
            c->watch_vectors[v >> 3] |= (uint8_t)(1u << (v & 7));
            c->watching_vectors = true;
        }
    }
    watch_pages(c, c->watches, count, true);
    c->mode_cs = c->s.seg[X86_CS].selector;
}

bool x86_cpu_selector(const X86Cpu *c, uint16_t selector, uint32_t *base, uint32_t *limit,
                      bool *big)
{
    X86Desc d;
    uint32_t table, table_limit;
    if (!(c->s.cr[0] & 1u) || (c->s.eflags & X86_FLAG_VM)) {
        *base = (uint32_t)selector << 4;
        *limit = 0xFFFF;
        *big = false;
        return true;
    }
    table = c->s.gdtr.base;
    table_limit = c->s.gdtr.limit;
    if (selector & 4) {
        if (!(c->s.ldtr.attr & X86_ATTR_P)) {
            return false;
        }
        table = c->s.ldtr.base;
        table_limit = c->s.ldtr.limit;
    }
    if ((uint32_t)(selector | 7u) > table_limit || x86_selector_null(selector)) {
        return false;
    }
    d.at = table + (selector & ~7u);
    d.lo = x86_cpu_peek32(c, d.at);
    d.hi = x86_cpu_peek32(c, d.at + 4);
    *base = x86_desc_base(&d);
    *limit = x86_desc_limit(&d);
    *big = (x86_desc_attr(&d) & X86_SEG_ATTR_BIG) != 0;
    return true;
}

bool x86_cpu_watch_hit(const X86Cpu *c, size_t *index, uint32_t *where, bool *write)
{
    if (!c->watch_met) {
        return false;
    }
    *index = c->watch_index;
    *where = c->watch_where;
    *write = c->watch_write;
    return true;
}

/* Watch `index` was met: the run stops after the instruction (the first met counts). */
static void met(X86Cpu *c, size_t index, uint32_t where, bool write)
{
    if (!c->running || c->stop != X86_STOP_NONE) {
        return;
    }
    c->stop = X86_STOP_WATCH;
    c->watch_met = true;
    c->watch_index = index;
    c->watch_where = where;
    c->watch_write = write;
    x86_event_update(c);
}

/* The first watch of `kind` and access over [first, last]. */
static void check(X86Cpu *c, unsigned kind, uint32_t first, uint32_t last, bool write)
{
    size_t i;
    unsigned access = write ? X86_PAGE_WATCH_WRITE : X86_PAGE_WATCH_READ;
    for (i = 0; i < c->watch_count; i++) {
        const X86Watch *w = &c->watches[i];
        if (w->kind == kind && (w->access & access) && first <= w->last && last >= w->first) {
            met(c, i, first > w->first ? first : w->first, write);
            return;
        }
    }
}

static void memory_watched(void *user, uint32_t address, uint32_t size, bool write)
{
    check((X86Cpu *)user, X86_WATCH_MEMORY, address, address + (size ? size : 1) - 1, write);
}

void x86_port_watched(X86Cpu *c, uint32_t port, unsigned size, bool write)
{
    check(c, X86_WATCH_PORT, port, port + size - 1, write);
}

static bool vector_watched(const X86Cpu *c, unsigned vector)
{
    return (c->watch_vectors[vector >> 3] >> (vector & 7)) & 1;
}

static void vector_met(X86Cpu *c, unsigned vector)
{
    size_t i;
    for (i = 0; i < c->watch_count; i++) {
        if (c->watches[i].kind == X86_WATCH_INTERRUPT && vector >= c->watches[i].first &&
            vector <= c->watches[i].last) {
            met(c, i, vector, false);
            return;
        }
    }
}

bool x86_soft_interrupt_watched(X86Cpu *c, unsigned vector)
{
    uint32_t at = c->s.seg[X86_CS].base + c->start_eip;
    if (!vector_watched(c, vector)) {
        return false;
    }
    if (c->int_skipping && c->int_skip == at) {
        c->int_skipping = false;   /* going on from a stop at it */
        return false;
    }
    vector_met(c, vector);
    if (c->stop != X86_STOP_WATCH) {
        return false;
    }
    c->s.eip = c->start_eip;   /* before it */
    return true;
}

void x86_code_entered(X86Cpu *c)
{
    size_t i;
    uint16_t cs = c->s.seg[X86_CS].selector;
    if (cs == c->mode_cs || c->mode != X86_MODE_PROTECTED) {
        c->mode_cs = c->mode == X86_MODE_PROTECTED ? cs : 0;
        return;
    }
    c->mode_cs = cs;
    if (!(c->s.seg[X86_CS].attr & X86_SEG_ATTR_BIG)) {
        return;
    }
    for (i = 0; i < c->watch_count; i++) {
        if (c->watches[i].kind == X86_WATCH_MODE) {
            met(c, i, c->s.seg[X86_CS].selector, false);
            return;
        }
    }
}

void x86_interrupt_entered(X86Cpu *c, unsigned vector)
{
    if (vector_watched(c, vector)) {
        vector_met(c, vector);
    }
}

/* Entering a block that starts at a breakpoint: stop, unless it is the
 * one to go on from. */
/* Kept out of line: inlined, it made the block loop of run_blocks 28 %
 * slower (the loop lost registers to it). */
static CORE_NOINLINE bool stops_at(X86Cpu *c, const X86Block *b)
{
    uint32_t phys;
    if (!b->breakpoint) {
        return false;
    }
    phys = x86_code_phys(c, c->s.seg[X86_CS].base + c->s.eip);
    if (c->break_skipping && c->break_skip == phys) {
        c->break_skipping = false;
        return false;
    }
    c->stop = X86_STOP_BREAK;
    return true;
}

/* What service() lets run next. */
enum { RUN_NOTHING, RUN_ONE, RUN_BLOCK };

/* Handles what c->event signals: the interrupt shadow, INTR and HLT. */
static unsigned service(X86Cpu *c)
{
    unsigned run = RUN_BLOCK;
    c->stale = false;
    if (c->inhibit) {
        c->inhibit = false;
        run = RUN_ONE;
    } else if (c->intr && (c->s.eflags & X86_FLAG_IF)) {
        uint8_t vector = c->host.int_ack != NULL ? c->host.int_ack(c->host.user) : 8;
        c->halted = false;
        c->resume = NULL;
        c->start_eip = c->s.eip;
        c->start_esp = c->s.regs[X86_ESP];
        c->delivering = X86_DELIVERING_BENIGN;
        c->interrupts++;
        x86_interrupt(c, vector, c->s.eip, X86_INT_EXTERNAL, 0);
        c->delivering = X86_DELIVERING_NONE;
        c->budget -= c->model->costs.hardware_interrupt;   /* real mode */
        run = RUN_NOTHING;
    } else if (c->halted) {
        if (!(c->s.eflags & X86_FLAG_IF)) {
            c->stop = X86_STOP_HALT;   /* only NMI or reset could wake it */
        } else {
            c->budget = 0;             /* time passes until an interrupt */
        }
        run = RUN_NOTHING;
    }
    x86_event_update(c);
    return run;
}

/* The block that follows `b`, which just ended: one of the two it was
 * chained to, or found in the cache and chained. */
static X86Block *next_block(X86Cpu *c, X86Block *b)
{
    uint32_t linear = c->s.seg[X86_CS].base + c->s.eip;
    uint32_t generation;
    X86Block *n;
    unsigned slot = linear == b->next_linear[1] ? 1 : 0;
    n = b->next[slot];
    if (n != NULL && b->next_linear[slot] == linear && b->chain_key == c->chain_key &&
        n->alive && x86_block_fits(c, n)) {
        return n;
    }
    generation = x86_cache_generation(c->cache);
    n = x86_cache_lookup(c);
    if (n != c->single_block && b != c->single_block && b->alive &&
        generation == x86_cache_generation(c->cache)) {
        if (b->chain_key != c->chain_key) {
            b->next[0] = b->next[1] = NULL;   /* chained through another TLB */
            b->chain_key = c->chain_key;
        }
        /* Keep the most recent successor in slot 0 and the one before in 1. */
        if (b->next[0] != n) {
            b->next[1] = b->next[0];
            b->next_linear[1] = b->next_linear[0];
        }
        b->next[0] = n;
        b->next_linear[0] = linear;
    }
    return n;
}

/* Runs blocks from CS:EIP (going on with the one stopped there, if any)
 * until the budget ends or c->event asks to look around; only one
 * instruction if `one`. */
static void run_blocks(X86Cpu *c, bool one)
{
    const X86Uop *u;
    const X86Uop *end;
    X86Block *b;
    if (CORE_UNLIKELY(c->queue_active)) {
        run_queue(c, one);
        return;
    }
    if (c->resume != NULL && c->resume_block->alive &&
        c->resume_linear == c->s.seg[X86_CS].base + c->s.eip) {
        u = c->resume;
        end = c->resume_end;
        b = c->resume_block;
    } else {
        b = x86_cache_lookup(c);
        u = b->uops;
        end = u + b->count;
        if (CORE_UNLIKELY(b->breakpoint) && stops_at(c, b)) {
            return;
        }
    }
    c->resume = NULL;
    if (one) {
        end = u + 1;
    }
    for (;;) {
        uint32_t eip = c->s.eip;
        c->start_eip = eip;
        c->start_esp = c->s.regs[X86_ESP];
        c->budget -= u->cycles;
        c->s.eip = eip + u->length;
        u->fn(c, u);
        u++;
        if (c->budget <= 0 || c->event || one) {
            if (c->queue_active && (u[-1].flags & X86_UOP_JUMP)) {
                c->queue_active = false;   /* it wrote ahead, then jumped */
            }
            /* Stopped inside the block: go on from here next time, if the
             * instruction ended where the next one starts. */
            if (u != b->uops + b->count && c->s.eip == eip + u[-1].length && b->alive &&
                b != c->single_block) {
                c->resume = u;
                c->resume_end = b->uops + b->count;
                c->resume_block = b;
                c->resume_linear = c->s.seg[X86_CS].base + c->s.eip;
            }
            return;
        }
        if (u == end) {
            if (c->s.eflags & X86_FLAG_TF) {
                return;   /* POPF or IRET set it: the run loop traces from here */
            }
            b = next_block(c, b);
            u = b->uops;
            end = u + b->count;
            if (CORE_UNLIKELY(b->breakpoint) && stops_at(c, b)) {
                return;
            }
        }
    }
}

X86StopReason x86_cpu_run(X86Cpu *c, int64_t cycles)
{
    c->budget = cycles;
    c->run_cycles = cycles;
    c->stop = X86_STOP_NONE;
    c->watch_met = false;
    c->running = true;
    x86_mode_update(c);   /* the state may have been changed from outside */
    x86_paging_update(c);
    x86_event_update(c);
    if (setjmp(c->fault_jump) != 0) {
        enter_fault(c);
    }
    while (c->budget > 0 && c->stop == X86_STOP_NONE) {
        bool one = false;
        bool trace;
        if (c->event) {
            unsigned run = service(c);
            if (run == RUN_NOTHING) {
                continue;
            }
            one = run == RUN_ONE;
        }
        trace = (c->s.eflags & X86_FLAG_TF) != 0;
        run_blocks(c, one || trace);
        if (trace && c->stop == X86_STOP_NONE) {
            c->resume = NULL;
            x86_interrupt(c, X86_EXC_DB, c->s.eip, X86_INT_EXCEPTION, 0);
        }
    }
    c->running = false;
    x86_flags_sync(c);
    c->cycles += (uint64_t)(c->run_cycles - c->budget);
    return c->stop;
}
