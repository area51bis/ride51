/*
 * emu/dos/dos_emm.c - The EMM386 equivalent (07 §7): the V86 monitor
 * under which the DOS runs, its pool of pages and upper memory. EMS 4.0
 * is in dos_ems.c, VCPI in dos_vcpi.c.
 *
 * At boot, when the configuration asks for it, the monitor takes a
 * system block of extended memory for its GDT, IDT, TSS (with an I/O
 * permission bitmap that allows every port), level 0 stack, page
 * directory and page tables covering all of RAM (and the SVGA's linear
 * frame buffer, for protected-mode programs), and the CPU goes on in
 * V86 mode with IOPL 3 (CLI, STI, PUSHF, POPF and IRET run as in real
 * mode, without the monitor). The page tables map every page to itself
 * except the upper memory blocks (C800h up to the page frame, or up to
 * F000h without EMS), backed by pages of the pool, the EMS page frame
 * (E000h-EFFFh) as dos_ems.c maps it, and the HMA's pages, which wrap to
 * the first 64 KB while programs keep the A20 gate off: the CPU's own A20
 * stays on, since the monitor's tables live above 1 MB, and the machine
 * tells the monitor what the gate is set to (pc_machine_set_monitor), as
 * EMM386 learns it by trapping the gate's ports. DMA addresses are
 * translated through the same tables.
 *
 * Every gate of the monitor's IDT (DPL 3, so INT n reaches them from V86
 * mode) leads to one stub whose trap brings the monitor here. INT n and
 * hardware interrupts are reflected to the real-mode handler of the IVT
 * (IRQs by the vectors they have in real mode, wherever the PICs point
 * them); exceptions 0-7 and 12 too, as real mode would take them. A #GP
 * is a HLT (the CPU halts as it would have) or a privileged instruction,
 * which ends the program with a message, as EMM386 does; any other #GP
 * goes to INT 0Dh. The pool: 4 KB pages from system blocks of extended
 * memory, taken as EMS, VCPI and upper memory need them (each at least
 * as large as the pool so far, so it stays a few blocks) and given back
 * when a block is empty: EMS and XMS share the memory, as with EMM386's
 * dynamic pool.
 */
#include "emu/dos/dos_internal.h"

#include "core/alloc.h"

#include <stdio.h>
#include <string.h>

/* The monitor's system block. */
#define T_GDT        0x0000u
#define T_IDT        0x0100u
#define T_TSS        0x0900u
#define TSS_IOMAP    0x68u
#define TSS_LIMIT    (TSS_IOMAP + 0x2000u)   /* the bitmap's last byte: FFh */
#define T_STACK_TOP  0x3000u
#define T_PDIR       0x3000u
#define T_PTABLES    0x4000u

/* GDT selectors. */
#define G_CODE0  0x08u   /* base F0000h: the gate's stub */
#define G_DATA0  0x10u   /* flat: the level 0 stack */
#define G_TSS    0x18u

#define PTE_USER_RW 0x007u   /* present, writable, user */
#define PAGE        0x1000u

/* Upper memory and the page frame, in 4 KB pages. */
#define UMB_FIRST_PAGE  0xC8u
#define FRAME_PAGE      0xE0u
#define UMB_END_NOEMS   0xF0u
#define HMA_PAGE        0x100u

/* Chunks of the pool are at least this many pages. */
#define CHUNK_MIN_PAGES 64u

static uint8_t *table_at(const Dos *d, uint32_t offset)
{
    return d->m->ram + d->emm.tables + offset;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ---- The pool ---------------------------------------------------------------- */

static uint32_t pool_pages(const DosEmm *e, uint32_t *free_pages)
{
    uint32_t total = 0, unused = 0;
    unsigned i;
    for (i = 0; i < EMM_CHUNKS; i++) {
        total += e->chunks[i].pages;
        unused += e->chunks[i].pages - e->chunks[i].used;
    }
    if (free_pages != NULL) {
        *free_pages = unused;
    }
    return total;
}

/* A new chunk from extended memory for at least part of `need` pages. */
static bool grow(Dos *d, uint32_t need)
{
    DosEmm *e = &d->emm;
    uint32_t want = pool_pages(e, NULL), largest = dos_xmem_largest_kb(d) / 4u;
    unsigned i;
    EmmChunk *c = NULL;
    for (i = 0; i < EMM_CHUNKS && c == NULL; i++) {
        c = e->chunks[i].pages == 0 ? &e->chunks[i] : NULL;
    }
    want = want > CHUNK_MIN_PAGES ? want : CHUNK_MIN_PAGES;
    want = want > need ? want : need;
    want = want < largest ? want : largest;
    if (c == NULL || want == 0) {
        return false;
    }
    c->handle = dos_xmem_alloc_system(d, want * 4u, &c->start);
    if (c->handle == 0) {
        return false;
    }
    c->pages = want;
    c->used = 0;
    c->bits = CORE_NEW_ARRAY(uint8_t, (want + 7u) / 8u);
    return true;
}

bool dos_emm_reserve(Dos *d, uint32_t count)
{
    uint32_t unused;
    pool_pages(&d->emm, &unused);
    while (unused < count) {
        if (!grow(d, count - unused)) {
            return false;
        }
        pool_pages(&d->emm, &unused);
    }
    return true;
}

bool dos_emm_page_alloc(Dos *d, uint32_t *physical)
{
    DosEmm *e = &d->emm;
    unsigned i;
    if (!dos_emm_reserve(d, 1)) {
        return false;
    }
    for (i = 0; i < EMM_CHUNKS; i++) {
        EmmChunk *c = &e->chunks[i];
        uint32_t p;
        if (c->used == c->pages) {
            continue;
        }
        for (p = 0; p < c->pages; p++) {
            if (c->bits[p / 8] == 0xFF) {
                p += 7;
            } else if (!(c->bits[p / 8] & (1u << (p % 8)))) {
                c->bits[p / 8] = (uint8_t)(c->bits[p / 8] | 1u << (p % 8));
                c->used++;
                *physical = c->start + p * PAGE;
                return true;
            }
        }
    }
    return false;
}

static EmmChunk *chunk_of(const DosEmm *e, uint32_t physical, uint32_t *index)
{
    unsigned i;
    for (i = 0; i < EMM_CHUNKS; i++) {
        const EmmChunk *c = &e->chunks[i];
        if (c->pages > 0 && physical >= c->start && physical - c->start < c->pages * PAGE) {
            *index = (physical - c->start) / PAGE;
            return (EmmChunk *)c;
        }
    }
    return NULL;
}

bool dos_emm_page_owned(const Dos *d, uint32_t physical)
{
    uint32_t p;
    const EmmChunk *c = chunk_of(&d->emm, physical & ~(PAGE - 1), &p);
    return c != NULL && (physical & (PAGE - 1)) == 0 && (c->bits[p / 8] & (1u << (p % 8)));
}

void dos_emm_page_free(Dos *d, uint32_t physical)
{
    uint32_t p;
    EmmChunk *c = chunk_of(&d->emm, physical, &p);
    if (c == NULL || !(c->bits[p / 8] & (1u << (p % 8)))) {
        return;
    }
    c->bits[p / 8] = (uint8_t)(c->bits[p / 8] & ~(1u << (p % 8)));
    if (--c->used == 0) {   /* an empty chunk goes back to extended memory */
        dos_xmem_free_system(d, c->handle);
        core_free(c->bits);
        memset(c, 0, sizeof(*c));
    }
}

uint32_t dos_emm_pages_free(const Dos *d)
{
    uint32_t unused;
    pool_pages(&d->emm, &unused);
    return unused + dos_xmem_free_kb(d) / 4u;
}

uint32_t dos_emm_pages_total(const Dos *d)
{
    return pool_pages(&d->emm, NULL) + dos_xmem_free_kb(d) / 4u;
}

static void pool_fini(Dos *d)
{
    unsigned i;
    for (i = 0; i < EMM_CHUNKS; i++) {
        core_free(d->emm.chunks[i].bits);
    }
}

/* ---- Page tables ------------------------------------------------------------------ */

void dos_emm_map(Dos *d, uint32_t page, uint32_t physical)
{
    if (page < d->emm.table_pages) {
        put32(table_at(d, T_PTABLES + page * 4u), (physical & ~(PAGE - 1)) | PTE_USER_RW);
        x86_cpu_invalidate_page(d->cpu, page * PAGE);
    }
}

uint32_t dos_emm_mapped(const Dos *d, uint32_t page)
{
    return page < d->emm.table_pages ? get32(table_at(d, T_PTABLES + page * 4u)) & ~(PAGE - 1)
                                     : page * PAGE;
}

/* The gate as programs set it: the HMA's pages are themselves or the
 * first 64 KB again. */
static void a20_changed(void *user, bool enabled)
{
    Dos *d = (Dos *)user;
    uint32_t page;
    d->emm.a20 = enabled;
    for (page = HMA_PAGE; page < HMA_PAGE + 16u; page++) {
        dos_emm_map(d, page, (enabled ? page : page - HMA_PAGE) * PAGE);
    }
}

/* DMA sees what the CPU sees in the first megabyte. */
static uint32_t dma_address(void *user, uint32_t address)
{
    const Dos *d = (const Dos *)user;
    if (address >= HMA_PAGE * PAGE) {
        return address;
    }
    return dos_emm_mapped(d, address / PAGE) | (address & (PAGE - 1));
}

/* ---- Tables and the switch to V86 mode ------------------------------------------- */

static void put_desc(uint8_t *at, uint32_t base, uint32_t limit, unsigned attr)
{
    if (limit > 0xFFFFFu) {
        attr |= 0x8000u;
        limit >>= 12;
    }
    put32(at, (limit & 0xFFFFu) | base << 16);
    put32(at + 4, ((base >> 16) & 0xFFu) | (attr & 0xFFu) << 8 | (limit & 0xF0000u) |
                      (attr & 0xF000u) << 8 | (base & 0xFF000000u));
}

static bool build_tables(Dos *d)
{
    DosEmm *e = &d->emm;
    uint32_t ram = d->m->ram_size > HMA_PAGE * PAGE + 0x10000u ? d->m->ram_size
                                                               : HMA_PAGE * PAGE + 0x10000u;
    uint32_t tables = (ram + 0x3FFFFFu) / 0x400000u, i;
    bool lfb = d->m->video == PC_VIDEO_SVGA;   /* one table more: the frame buffer's 4 MB */
    uint32_t size = T_PTABLES + (tables + (lfb ? 1u : 0u)) * PAGE;
    e->tables_handle = dos_xmem_alloc_system(d, size / 1024u, &e->tables);
    if (e->tables_handle == 0) {
        return false;
    }
    e->table_pages = tables * 1024u;
    memset(table_at(d, 0), 0, size);
    put_desc(table_at(d, T_GDT + G_CODE0), PC_ROM_BASE, 0xFFFF, 0x009A);
    put_desc(table_at(d, T_GDT + G_DATA0), 0, 0xFFFFFFFFu, 0x4092);
    put_desc(table_at(d, T_GDT + G_TSS), e->tables + T_TSS, TSS_LIMIT, 0x008B);   /* busy */
    for (i = 0; i < 256; i++) {   /* 32-bit interrupt gates, DPL 3 */
        put32(table_at(d, T_IDT + i * 8u), DR_EMM_GATE | (uint32_t)G_CODE0 << 16);
        put32(table_at(d, T_IDT + i * 8u + 4u), 0xEE00u);
    }
    put32(table_at(d, T_TSS + 4), e->tables + T_STACK_TOP);   /* ESP0, SS0 */
    put32(table_at(d, T_TSS + 8), G_DATA0);
    put32(table_at(d, T_TSS + 0x64), (uint32_t)TSS_IOMAP << 16);
    *table_at(d, T_TSS + TSS_LIMIT) = 0xFF;   /* every port allowed, then the end */
    for (i = 0; i < tables; i++) {
        put32(table_at(d, T_PDIR + i * 4u), (e->tables + T_PTABLES + i * PAGE) | PTE_USER_RW);
    }
    for (i = 0; i < e->table_pages; i++) {
        put32(table_at(d, T_PTABLES + i * 4u), i * PAGE | PTE_USER_RW);
    }
    if (lfb) {
        uint32_t base = pc_machine_lfb_address(d->m), table = T_PTABLES + tables * PAGE;
        put32(table_at(d, T_PDIR + (base >> 22) * 4u), (e->tables + table) | PTE_USER_RW);
        for (i = 0; i < 1024; i++) {
            put32(table_at(d, table + i * 4u), (base + i * PAGE) | PTE_USER_RW);
        }
    }
    return true;
}

void dos_emm_load_tables(const Dos *d, X86State *s)
{
    const DosEmm *e = &d->emm;
    s->cr[0] |= X86_CR0_PE | X86_CR0_PG;
    s->cr[3] = e->tables + T_PDIR;
    s->gdtr.base = e->tables + T_GDT;
    s->gdtr.limit = 0x1F;
    s->idtr.base = e->tables + T_IDT;
    s->idtr.limit = 0x7FF;
    memset(&s->ldtr, 0, sizeof(s->ldtr));
    s->task.selector = G_TSS;
    s->task.base = e->tables + T_TSS;
    s->task.limit = TSS_LIMIT;
    s->task.attr = 0x008B;
}

void dos_emm_enter_real(Dos *d, const uint16_t segs[X86_SEG_COUNT], uint32_t eip,
                        const uint32_t regs[8], uint32_t eflags)
{
    X86State *s = x86_cpu_state(d->cpu);
    uint32_t cr3 = s->cr[3];
    bool paged = (s->cr[0] & X86_CR0_PG) != 0;
    unsigned i;
    memcpy(s->regs, regs, sizeof(s->regs));
    s->eip = eip & 0xFFFF;
    eflags = (eflags & ~(X86_FLAG_NT | X86_FLAG_RF | X86_FLAG_VM)) | 0x2u;
    if (!d->emm.active) {
        s->cr[0] &= ~(X86_CR0_PE | X86_CR0_PG);
        s->idtr.base = 0;   /* real mode's interrupts go through the IVT */
        s->idtr.limit = 0x3FF;
        s->eflags = eflags;
        for (i = 0; i < X86_SEG_COUNT; i++) {
            X86Segment *seg = &s->seg[i];
            seg->selector = segs[i];
            seg->base = (uint32_t)segs[i] << 4;
            seg->limit = 0xFFFF;
            seg->attr = i == X86_CS ? 0x009B : 0x0093;
        }
        x86_cpu_sync(d->cpu);
        return;
    }
    dos_emm_load_tables(d, s);
    s->eflags = eflags | X86_FLAG_VM | X86_FLAG_IOPL;
    x86_cpu_sync(d->cpu);
    if (!paged || cr3 != s->cr[3]) {
        x86_cpu_flush_tlb(d->cpu);
    }
    x86_cpu_load_segments(d->cpu, segs);
}

/* ---- Interrupts and exceptions from V86 mode ------------------------------------- */

/* The V86 program as the gate found it. */
typedef struct V86 {
    uint16_t segs[X86_SEG_COUNT];
    uint32_t eip, eflags;
    uint32_t regs[8];
} V86;

static void resume(Dos *d, const V86 *v)
{
    dos_emm_enter_real(d, v->segs, v->eip, v->regs, v->eflags);
}

/* As the CPU in real mode would: an interrupt frame on the program's
 * stack, the IVT's handler. */
static void reflect(Dos *d, V86 *v, unsigned vector)
{
    uint16_t ss = v->segs[X86_SS], sp = (uint16_t)(v->regs[X86_ESP] - 6);
    uint8_t frame[6], target[4];
    frame[0] = (uint8_t)v->eip;
    frame[1] = (uint8_t)(v->eip >> 8);
    frame[2] = (uint8_t)v->segs[X86_CS];
    frame[3] = (uint8_t)(v->segs[X86_CS] >> 8);
    frame[4] = (uint8_t)v->eflags;
    frame[5] = (uint8_t)(v->eflags >> 8);
    if (sp <= 0xFFFA) {
        dos_write_guest(d, dos_linear(ss, sp), frame, sizeof(frame));
    } else {   /* the frame wraps in the stack's segment */
        unsigned i;
        for (i = 0; i < sizeof(frame); i++) {
            dos_poke8(d, dos_linear(ss, (uint16_t)(sp + i)), frame[i]);
        }
    }
    x86_set_reg16(v->regs, X86_ESP, sp);
    dos_read_guest(d, vector * 4u, target, sizeof(target));
    v->segs[X86_CS] = (uint16_t)(target[2] | target[3] << 8);
    v->eip = (uint32_t)(target[0] | target[1] << 8);
    v->eflags &= ~(X86_FLAG_IF | X86_FLAG_TF);
    resume(d, v);
}

/* The real-mode vector of the IRQ the PICs gave as `vector`. */
static unsigned irq_vector(const Dos *d, unsigned vector)
{
    unsigned master = d->m->pic.chip[0].vector_base, slave = d->m->pic.chip[1].vector_base;
    if (vector - master < 8u) {
        return 0x08u + vector - master;
    }
    if (vector - slave < 8u) {
        return 0x70u + vector - slave;
    }
    return vector;
}

/* Ends the program with a message, as EMM386 stops one it cannot run. */
static void end_program(Dos *d, V86 *v, const char *what)
{
    char text[112];
    snprintf(text, sizeof(text), "\r\nEMM386: %s at %04X:%04X; the program is ended\r\n", what,
             v->segs[X86_CS], (unsigned)v->eip);
    dos_console_message(d, text);
    x86_set_reg16(v->regs, X86_EAX, 0x4CFF);
    reflect(d, v, 0x21);
}

static bool is_prefix(uint8_t b)
{
    return b == 0x26 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x64 || b == 0x65 ||
           b == 0x66 || b == 0x67 || b == 0xF0 || b == 0xF2 || b == 0xF3;
}

/* What the monitor does for an instruction V86 mode may not run, as
 * EMM386 does: reads of the control, debug and test registers, writes of
 * the debug and test registers and CLTS are emulated; HLT halts; LGDT,
 * LIDT, LMSW and writes of CR0-CR4 (a program taking the machine over)
 * end the program. Anything else that faults goes to INT 0Dh. */
static void general_protection(Dos *d, V86 *v)
{
    X86State *s = x86_cpu_state(d->cpu);
    uint32_t at = dos_linear(v->segs[X86_CS], 0);
    unsigned length = 0, op, op2, modrm, reg, rm;
    op = dos_peek8(d, at + (v->eip & 0xFFFF));
    while (is_prefix((uint8_t)op) && length < 14) {
        length++;
        op = dos_peek8(d, at + ((v->eip + length) & 0xFFFF));
    }
    if (op == 0xF4) {   /* HLT: halt as the CPU would have */
        v->eip = (v->eip + length + 1) & 0xFFFF;
        resume(d, v);
        x86_cpu_halt(d->cpu);
        return;
    }
    if (op != 0x0F) {
        reflect(d, v, 0x0D);   /* what real mode does with a #GP */
        return;
    }
    op2 = dos_peek8(d, at + ((v->eip + length + 1) & 0xFFFF));
    modrm = dos_peek8(d, at + ((v->eip + length + 2) & 0xFFFF));
    reg = (modrm >> 3) & 7;
    rm = modrm & 7;
    switch (op2) {
    case 0x06:   /* CLTS: the monitor never sets TS */
        v->eip = (v->eip + length + 2) & 0xFFFF;
        resume(d, v);
        return;
    case 0x20:   /* MOV r32, CRn */
        v->regs[rm] = reg < 5 ? s->cr[reg] : 0;
        break;
    case 0x21:   /* MOV r32, DRn */
        v->regs[rm] = s->dr[reg];
        break;
    case 0x23:   /* MOV DRn, r32 */
        s->dr[reg] = v->regs[rm];
        break;
    case 0x24:   /* MOV r32, TRn */
        v->regs[rm] = s->tr[reg];
        break;
    case 0x26:   /* MOV TRn, r32 */
        s->tr[reg] = v->regs[rm];
        break;
    case 0x01:
        if (reg == 2 || reg == 3 || reg == 6) {
            end_program(d, v, reg == 6   ? "privileged instruction (LMSW)"
                              : reg == 2 ? "privileged instruction (LGDT)"
                                         : "privileged instruction (LIDT)");
            return;
        }
        reflect(d, v, 0x0D);
        return;
    case 0x22:
        end_program(d, v, "privileged instruction (MOV CRn, reg)");
        return;
    default:
        reflect(d, v, 0x0D);
        return;
    }
    v->eip = (v->eip + length + 3) & 0xFFFF;   /* 0Fh, the opcode, the register */
    resume(d, v);
}

static bool has_error_code(unsigned vector)
{
    return vector == 8 || (vector >= 10 && vector <= 14) || vector == 17;
}

X86TrapResult dos_emm_gate(Dos *d)
{
    const X86State *s = x86_cpu_state_const(d->cpu);
    unsigned vector;
    X86InterruptKind kind;
    uint32_t at;
    const uint8_t *frame;
    V86 v;
    if (!d->emm.active) {
        return X86_TRAP_STOP;
    }
    x86_cpu_last_interrupt(d->cpu, &vector, &kind);
    /* the frame on the level 0 stack, in the monitor's own block (flat) */
    at = s->seg[X86_SS].base + s->regs[X86_ESP];
    if (kind == X86_INT_EXCEPTION && has_error_code(vector)) {
        at += 4;
    }
    if (at < d->emm.tables || at + 36 > d->emm.tables + T_STACK_TOP) {
        return X86_TRAP_STOP;
    }
    frame = d->m->ram + at;   /* EIP, CS, EFLAGS, ESP, SS, ES, DS, FS, GS */
    v.eip = get32(frame);
    v.segs[X86_CS] = (uint16_t)get32(frame + 4);
    v.eflags = get32(frame + 8);
    memcpy(v.regs, s->regs, sizeof(v.regs));
    v.regs[X86_ESP] = get32(frame + 12);
    v.segs[X86_SS] = (uint16_t)get32(frame + 16);
    v.segs[X86_ES] = (uint16_t)get32(frame + 20);
    v.segs[X86_DS] = (uint16_t)get32(frame + 24);
    v.segs[X86_FS] = (uint16_t)get32(frame + 28);
    v.segs[X86_GS] = (uint16_t)get32(frame + 32);
    if (!(v.eflags & X86_FLAG_VM)) {
        return X86_TRAP_STOP;   /* only V86 code runs under these tables */
    }
    switch (kind) {
    case X86_INT_EXTERNAL:
        reflect(d, &v, irq_vector(d, vector));
        break;
    case X86_INT_SOFTWARE:
        reflect(d, &v, vector);
        break;
    default:
        if (vector == 13) {
            general_protection(d, &v);
        } else if (vector < 8 || vector == 12 || vector == 16) {
            reflect(d, &v, vector);
        } else {
            char what[32];
            snprintf(what, sizeof(what), "exception %02Xh", vector);
            end_program(d, &v, what);
        }
        break;
    }
    return X86_TRAP_CONTINUE;
}

/* ---- Upper memory blocks ---------------------------------------------------------- */

static void umb_insert(DosEmm *e, unsigned at, uint16_t seg, uint16_t paras, bool used)
{
    memmove(&e->umbs[at + 1], &e->umbs[at], (e->umb_count - at) * sizeof(e->umbs[0]));
    e->umbs[at].seg = seg;
    e->umbs[at].paras = paras;
    e->umbs[at].used = used;
    e->umb_count++;
}

static void umb_remove(DosEmm *e, unsigned at)
{
    e->umb_count--;
    memmove(&e->umbs[at], &e->umbs[at + 1], (e->umb_count - at) * sizeof(e->umbs[0]));
}

/* Free blocks next to each other become one. */
static void umb_merge(DosEmm *e)
{
    unsigned i = 0;
    while (i + 1 < e->umb_count) {
        EmmUmb *a = &e->umbs[i], *b = &e->umbs[i + 1];
        if (!a->used && !b->used && a->seg + a->paras == b->seg) {
            a->paras = (uint16_t)(a->paras + b->paras);
            umb_remove(e, i + 1);
        } else {
            i++;
        }
    }
}

static uint16_t umb_largest(const DosEmm *e)
{
    uint16_t largest = 0;
    unsigned i;
    for (i = 0; i < e->umb_count; i++) {
        if (!e->umbs[i].used && e->umbs[i].paras > largest) {
            largest = e->umbs[i].paras;
        }
    }
    return largest;
}

/* XMS's answer when the request is too large. */
static unsigned umb_short(const DosEmm *e, uint16_t *largest)
{
    *largest = umb_largest(e);
    return *largest > 0 ? XE_SMALLER_UMB : XE_NO_UMB;
}

unsigned dos_emm_umb_alloc(Dos *d, uint16_t paras, uint16_t *seg, uint16_t *largest)
{
    DosEmm *e = &d->emm;
    unsigned i;
    for (i = 0; i < e->umb_count; i++) {
        EmmUmb *b = &e->umbs[i];
        if (!b->used && b->paras >= paras && paras > 0) {
            if (b->paras > paras && e->umb_count < EMM_UMBS) {
                umb_insert(e, i + 1, (uint16_t)(b->seg + paras), (uint16_t)(b->paras - paras),
                           false);
                b = &e->umbs[i];
                b->paras = paras;
            }
            b->used = true;
            *seg = b->seg;
            *largest = b->paras;
            return XE_NONE;
        }
    }
    return umb_short(e, largest);
}

static int umb_find(const DosEmm *e, uint16_t seg)
{
    unsigned i;
    for (i = 0; i < e->umb_count; i++) {
        if (e->umbs[i].used && e->umbs[i].seg == seg) {
            return (int)i;
        }
    }
    return -1;
}

unsigned dos_emm_umb_free(Dos *d, uint16_t seg)
{
    int i = umb_find(&d->emm, seg);
    if (i < 0) {
        return XE_UMB_SEGMENT;
    }
    d->emm.umbs[i].used = false;
    umb_merge(&d->emm);
    return XE_NONE;
}

unsigned dos_emm_umb_resize(Dos *d, uint16_t seg, uint16_t paras, uint16_t *largest)
{
    DosEmm *e = &d->emm;
    int i = umb_find(e, seg);
    EmmUmb *b;
    if (i < 0) {
        return XE_UMB_SEGMENT;
    }
    b = &e->umbs[i];
    if (paras > b->paras) {   /* grows into the free block after it, if any */
        EmmUmb *next = (unsigned)i + 1 < e->umb_count ? &e->umbs[i + 1] : NULL;
        uint32_t room = b->paras;
        if (next != NULL && !next->used && b->seg + b->paras == next->seg) {
            room += next->paras;
        }
        if (room < paras) {
            *largest = (uint16_t)room;
            return XE_SMALLER_UMB;
        }
        next->seg = (uint16_t)(next->seg + (paras - b->paras));
        next->paras = (uint16_t)(next->paras - (paras - b->paras));
        b->paras = paras;
        if (next->paras == 0) {
            umb_remove(e, (unsigned)i + 1);
        }
        return XE_NONE;
    }
    if (paras < b->paras && e->umb_count < EMM_UMBS) {
        umb_insert(e, (unsigned)i + 1, (uint16_t)(seg + paras), (uint16_t)(b->paras - paras),
                   false);
        e->umbs[i].paras = paras;
        umb_merge(e);
    }
    return XE_NONE;
}

/* Pages of the pool behind upper memory, cleared. */
static bool build_upper_memory(Dos *d)
{
    DosEmm *e = &d->emm;
    uint32_t end = e->ems ? FRAME_PAGE : UMB_END_NOEMS, page;
    if (!dos_emm_reserve(d, end - UMB_FIRST_PAGE)) {
        return false;
    }
    for (page = UMB_FIRST_PAGE; page < end; page++) {
        uint32_t physical;
        if (!dos_emm_page_alloc(d, &physical)) {
            return false;
        }
        memset(d->m->ram + physical, 0, PAGE);
        x86_memmap_touch(&d->m->memory, physical, PAGE);
        dos_emm_map(d, page, physical);
    }
    e->umb_count = 0;
    umb_insert(e, 0, (uint16_t)(UMB_FIRST_PAGE * (PAGE / 16u)),
               (uint16_t)((end - UMB_FIRST_PAGE) * (PAGE / 16u)), false);
    return true;
}

/* ---- Installation ----------------------------------------------------------------- */

static void write_stubs(Dos *d)
{
    static const struct { uint16_t at, trap; uint8_t then; } STUBS[] = {
        { DR_EMS, DOS_TRAP_EMS, 0xCF },              /* IRET */
        { DR_EMS_BACK, DOS_TRAP_EMS_BACK, 0xCF },
        { DR_EMM_GATE, DOS_TRAP_EMM_GATE, 0xF4 },    /* never reached */
        { DR_VCPI_PM, DOS_TRAP_VCPI_PM, 0xCB },      /* RETF (32-bit code) */
    };
    uint8_t *rom = d->m->rom;
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(STUBS); i++) {
        uint8_t *p = rom + STUBS[i].at;
        p[0] = 0x0F;
        p[1] = 0x3F;
        p[2] = (uint8_t)STUBS[i].trap;
        p[3] = (uint8_t)(STUBS[i].trap >> 8);
        p[4] = STUBS[i].then;
    }
    x86_memmap_touch(&d->m->memory, PC_ROM_BASE + DR_EMS, DR_END - DR_EMS);
}

void dos_emm_install(Dos *d)
{
    DosEmm *e = &d->emm;
    X86State *s = x86_cpu_state(d->cpu);
    PcMonitor monitor;
    uint16_t segs[X86_SEG_COUNT];
    unsigned i;
    dos_ems_fini(d);
    pool_fini(d);
    memset(e, 0, sizeof(*e));
    d->umb_spacer = 0;
    d->umb_linked = false;
    write_stubs(d);
    if (d->sys.emm == DOS_EMM_NONE || d->xmem.end <= d->xmem.base) {
        return;
    }
    e->ems = d->sys.emm == DOS_EMM_EMS;
    if (!build_tables(d) || !build_upper_memory(d)) {
        /* too little extended memory: no EMM, as EMM386 would not load */
        for (i = 0; i < EMM_CHUNKS; i++) {
            dos_xmem_free_system(d, e->chunks[i].handle);
        }
        dos_xmem_free_system(d, e->tables_handle);
        pool_fini(d);
        memset(e, 0, sizeof(*e));
        return;
    }
    dos_ems_init(d);
    e->vcpi_master = 0x08;
    e->vcpi_slave = 0x70;
    e->active = true;
    monitor.user = d;
    monitor.a20 = a20_changed;
    monitor.dma_address = dma_address;
    pc_machine_set_monitor(d->m, &monitor);   /* tells the gate at once */
    dos_poke16(d, 0x67u * 4u, DG_EMM_ENTRY);
    dos_poke16(d, 0x67u * 4u + 2, DOS_EMM_SEG);
    for (i = 0; i < X86_SEG_COUNT; i++) {
        segs[i] = s->seg[i].selector;
    }
    dos_emm_enter_real(d, segs, s->eip, s->regs, s->eflags);
}

void dos_emm_destroy(Dos *d)
{
    dos_ems_fini(d);
    pool_fini(d);
    memset(&d->emm, 0, sizeof(d->emm));
}
