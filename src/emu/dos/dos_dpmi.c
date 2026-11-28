/*
 * emu/dos/dos_dpmi.c - The built-in DPMI 0.9 host (07 §7, D-018): the mode
 * switch, its tables, interrupts and exceptions, and the switches between
 * modes. Its INT 31h services are in dos_dpmi31.c.
 *
 * A client finds the host through INT 2Fh/1687h and far-calls its mode
 * switch. The host then takes a block of extended memory for its GDT,
 * IDT, TSS, LDT (8192 descriptors), level 0 stack and the locked stack,
 * and returns to the client at level 3 with IOPL 3 (CLI, STI and ports
 * are the client's own), CS, DS and SS selectors for its real-mode
 * segments and ES one for its PSP. Paging stays off, or on with the EMM's
 * page tables when the DOS runs in V86 mode (they map extended memory to
 * itself): linear addresses above 1 MB are physical, so memory blocks are
 * the DOS's extended memory as it is. Its "real mode" is then V86 mode
 * under the EMM (dos_emm_enter_real).
 *
 * Every IDT gate leads to one stub whose trap brings the host here. The
 * CPU tells how the gate was entered (INT n, a hardware interrupt, an
 * exception), so IRQ 0-7 are told apart from exceptions 8-15 without
 * moving the PIC. The host then calls the client's handler (an interrupt
 * frame on its stack, at its level), reflects the interrupt to real mode
 * (through the IVT) or calls the client's exception handler on the
 * locked stack. Switches to real mode keep the protected-mode state to go
 * back to (contexts, DPMI_DEPTH deep); the host sets the CPU's state
 * itself (x86_cpu_sync) rather than running mode switch code.
 *
 * Interrupts that come in real mode reach the client's protected-mode
 * handlers too, as DPMI 0.9 asks for the hardware's (IRQ 0-15), 1Ch, 23h
 * and 24h (BIOS's INT 08h calls INT 1Ch in real mode; an IRQ may come
 * while the client is in the DOS): when the client sets a handler of its
 * own for one of them (0205h), the host points its IVT entry at a stub of
 * its own (keeping what it was, which 0200h and 0201h then give and set);
 * the stub calls the handler on the locked stack and IRETs in real mode.
 * Reflections to real mode (the default handler, 0300h) go to what the
 * IVT had, so a handler that chains goes on to real mode's.
 */
#include "emu/dos/dos_internal.h"

#include <stdio.h>
#include <string.h>

/* The host's block of extended memory. */
#define HOST_KB       128u
#define HB_GDT        0x0000u
#define HB_IDT        0x0100u
#define HB_TSS        0x0900u
#define HB_STACK0_TOP 0x2000u
#define HB_LOCKED     0x2000u    /* the locked stack */
#define LOCKED_SIZE   0x2000u
#define HB_LDT        0x10000u

/* The host's data in conventional memory (the client allocates it):
 * stacks for the switches to real mode. */
#define DATA_PARAS    0x100u
#define RM_STACK      0x200u     /* bytes per switch */
#define PM_STACK      0x400u     /* of the locked stack per callback or exception */

/* GDT selectors. */
#define G_CODE0   0x08u   /* the host's code at level 0 (base F0000h) */
#define G_DATA0   0x10u   /* flat data at level 0: the level 0 stack */
#define G_TSS     0x18u
#define G_LDT     0x20u
#define G_CODE3   0x2Bu   /* the host's code at level 3 (base F0000h) */
#define G_STACK3  0x33u   /* the locked stack */

/* What a context waits for when it is taken back. */
enum {
    DPMI_BACK_REFLECT,    /* an interrupt reflected to real mode: registers back to the client */
    DPMI_BACK_CALL,       /* 0300h-0302h: registers into the call structure */
    DPMI_BACK_CALLBACK,   /* a real-mode callback's procedure, in protected mode */
    DPMI_BACK_RMINT       /* an interrupt from real mode in the client's handler */
};

/* The interrupts of DR_DPMI_RM_INT's stubs, by index. */
static const uint8_t RM_INT_VECTORS[DPMI_RM_INTS] = {
    0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,   /* IRQ 0-7 */
    0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77,   /* IRQ 8-15 */
    0x1C, 0x23, 0x24,
};

/* `vector`'s index among them, or -1. */
static int rm_int_index(unsigned vector)
{
    unsigned i;
    for (i = 0; i < DPMI_RM_INTS; i++) {
        if (RM_INT_VECTORS[i] == vector) {
            return (int)i;
        }
    }
    return -1;
}

#define DPMI_VERSION 0x005Au   /* 0.90 */

/* The flags a real-mode handler gives back to the client. */
#define RESULT_FLAGS (X86_FLAG_CF | X86_FLAG_PF | X86_FLAG_AF | X86_FLAG_ZF | X86_FLAG_SF | \
                      X86_FLAG_DF | X86_FLAG_OF)

/* ---- Descriptors ---------------------------------------------------------- */

static void write_desc(Dos *d, uint32_t at, uint32_t base, uint32_t limit, unsigned attr)
{
    uint32_t lo, hi;
    if (limit > 0xFFFFFu) {
        attr |= 0x8000u;
        limit >>= 12;
    } else {
        attr &= ~0x8000u;
    }
    lo = (limit & 0xFFFFu) | base << 16;
    hi = ((base >> 16) & 0xFFu) | (attr & 0xFFu) << 8 | (limit & 0xF0000u) |
         (attr & 0xF000u) << 8 | (base & 0xFF000000u);
    dos_poke32(d, at, lo);
    dos_poke32(d, at + 4, hi);
}

static void write_gate(Dos *d, uint32_t at, uint16_t selector, uint32_t offset, unsigned type)
{
    dos_poke32(d, at, (offset & 0xFFFFu) | (uint32_t)selector << 16);
    dos_poke32(d, at + 4, (offset & 0xFFFF0000u) | (0x80u | 0x60u | type) << 8);
}

bool dos_dpmi_descriptor_ok(const Dos *d, uint16_t selector)
{
    unsigned index = selector >> 3;
    return (selector & 4) && index < DPMI_LDT_SIZE &&
           (d->dpmi.ldt_used[index / 8] & (1u << (index % 8)));
}

uint32_t dos_dpmi_descriptor_at(const Dos *d, uint16_t selector)
{
    return d->dpmi.host + ((selector & 4) ? HB_LDT : HB_GDT) + (selector & ~7u);
}

void dos_dpmi_set_segment(Dos *d, uint16_t selector, uint32_t base, uint32_t limit,
                          unsigned attr)
{
    write_desc(d, dos_dpmi_descriptor_at(d, selector), base, limit, attr);
}

uint32_t dos_dpmi_selector_base(Dos *d, uint16_t selector)
{
    uint32_t at = dos_dpmi_descriptor_at(d, selector);
    uint32_t lo = dos_peek32(d, at), hi = dos_peek32(d, at + 4);
    return (lo >> 16) | (hi & 0xFFu) << 16 | (hi & 0xFF000000u);
}

/* The B/D bit of a selector's descriptor. */
static bool selector_big(Dos *d, uint16_t selector)
{
    return (dos_peek32(d, dos_dpmi_descriptor_at(d, selector) + 4) & 0x400000u) != 0;
}

uint16_t dos_dpmi_alloc_descriptors(Dos *d, unsigned count)
{
    DosDpmi *h = &d->dpmi;
    unsigned first, i;
    if (count == 0) {
        return 0;
    }
    for (first = 1; first + count <= DPMI_LDT_SIZE; first++) {
        for (i = 0; i < count; i++) {
            unsigned index = first + i;
            if (h->ldt_used[index / 8] & (1u << (index % 8))) {
                break;
            }
        }
        if (i == count) {
            for (i = 0; i < count; i++) {
                unsigned index = first + i;
                uint16_t selector = (uint16_t)(index << 3 | 7);
                h->ldt_used[index / 8] = (uint8_t)(h->ldt_used[index / 8] | 1u << (index % 8));
                dos_dpmi_set_segment(d, selector, 0, 0, 0x00F2);   /* data, level 3 */
            }
            return (uint16_t)(first << 3 | 7);
        }
        first += i;   /* past the descriptor in use */
    }
    return 0;
}

bool dos_dpmi_free_descriptor(Dos *d, uint16_t selector)
{
    unsigned index = selector >> 3;
    if (!dos_dpmi_descriptor_ok(d, selector)) {
        return false;
    }
    d->dpmi.ldt_used[index / 8] = (uint8_t)(d->dpmi.ldt_used[index / 8] & ~(1u << (index % 8)));
    dos_poke32(d, dos_dpmi_descriptor_at(d, selector), 0);
    dos_poke32(d, dos_dpmi_descriptor_at(d, selector) + 4, 0);
    return true;
}

uint16_t dos_dpmi_segment_selector(Dos *d, uint16_t segment)
{
    DosDpmi *h = &d->dpmi;
    uint16_t selector;
    unsigned i;
    for (i = 0; i < h->seg_count; i++) {
        if (h->seg_value[i] == segment) {
            return h->seg_selector[i];
        }
    }
    if (h->seg_count == DPMI_SEGMENTS || (selector = dos_dpmi_alloc_descriptors(d, 1)) == 0) {
        return 0;
    }
    dos_dpmi_set_segment(d, selector, (uint32_t)segment << 4, 0xFFFF, 0x00F2);
    h->seg_value[h->seg_count] = segment;
    h->seg_selector[h->seg_count++] = selector;
    return selector;
}

/* ---- The host's tables -------------------------------------------------------- */

static bool build_host(Dos *d, bool big)
{
    DosDpmi *h = &d->dpmi;
    unsigned error, v;
    DosXblock *b;
    unsigned type = big ? 0xE : 0x6;   /* 32 or 16-bit interrupt gates */
    unsigned d_bit = big ? 0x4000u : 0;
    h->host_handle = dos_xmem_alloc(d, HOST_KB, &error);
    if (h->host_handle == 0) {
        return false;
    }
    b = dos_xmem_block(d, h->host_handle);
    b->dpmi = true;
    h->host = b->start;
    memset(d->m->ram + h->host, 0, HOST_KB * 1024u);
    x86_memmap_touch(&d->m->memory, h->host, HOST_KB * 1024u);
    write_desc(d, h->host + HB_GDT + G_CODE0, BIOS_SEG << 4, 0xFFFF, 0x009A | d_bit);
    write_desc(d, h->host + HB_GDT + G_DATA0, 0, 0xFFFFFFFFu, 0x4092);
    write_desc(d, h->host + HB_GDT + G_TSS, h->host + HB_TSS, 0x67, 0x008B);
    write_desc(d, h->host + HB_GDT + G_LDT, h->host + HB_LDT, 0xFFFF, 0x0082);
    write_desc(d, h->host + HB_GDT + (G_CODE3 & ~3u), BIOS_SEG << 4, 0xFFFF, 0x00FA | d_bit);
    write_desc(d, h->host + HB_GDT + (G_STACK3 & ~3u), h->host + HB_LOCKED, LOCKED_SIZE - 1,
               0x00F2 | d_bit);
    for (v = 0; v < 256; v++) {
        write_gate(d, h->host + HB_IDT + v * 8, G_CODE0, DR_DPMI_GATE, type);
        h->pm_sel[v] = G_CODE3;
        h->pm_off[v] = DR_DPMI_DEFAULT + v * 7u;
    }
    dos_poke32(d, h->host + HB_TSS + 4, HB_STACK0_TOP + h->host);   /* ESP0, SS0 */
    dos_poke32(d, h->host + HB_TSS + 8, G_DATA0);
    dos_poke16(d, h->host + HB_TSS + 0x66, 0x68);   /* no I/O bitmap: IOPL 3 */
    memset(h->ldt_used, 0, sizeof(h->ldt_used));
    memset(h->exc_sel, 0, sizeof(h->exc_sel));
    memset(h->callbacks, 0, sizeof(h->callbacks));
    h->seg_count = 0;
    h->depth = 0;
    h->locked_sp = LOCKED_SIZE;
    return true;
}

/* The CPU's protected-mode registers for the host's tables. */
static void load_tables(Dos *d, X86State *s)
{
    DosDpmi *h = &d->dpmi;
    s->cr[0] |= X86_CR0_PE;   /* paging stays as the EMM has it (or off) */
    s->eflags &= ~X86_FLAG_VM;
    s->gdtr.base = h->host + HB_GDT;
    s->gdtr.limit = 0x3F;
    s->idtr.base = h->host + HB_IDT;
    s->idtr.limit = 0x7FF;
    s->ldtr.selector = G_LDT;
    s->ldtr.base = h->host + HB_LDT;
    s->ldtr.limit = 0xFFFF;
    s->ldtr.attr = 0x0082;
    s->task.selector = G_TSS;
    s->task.base = h->host + HB_TSS;
    s->task.limit = 0x67;
    s->task.attr = 0x008B;
}

/* ---- Moving between modes ------------------------------------------------------ */

/* Resumes `state` (protected mode): every segment register loaded again
 * from its selector, as a host that saved them reloads them on its way
 * back, so a descriptor the client changed (INT 31h/0007h-0009h, 000Ch:
 * DJGPP's sbrk grows DS and CS's limits) is seen at once. */
static void resume(Dos *d, const X86State *state)
{
    X86State *s = x86_cpu_state(d->cpu);
    uint16_t selectors[X86_SEG_COUNT];
    unsigned seg;
    *s = *state;
    for (seg = 0; seg < X86_SEG_COUNT; seg++) {
        selectors[seg] = state->seg[seg].selector;
    }
    x86_cpu_load_segments(d->cpu, selectors);
    x86_cpu_sync(d->cpu);
}

/* The CPU in real mode (V86 mode under the EMM) at cs:ip with the given
 * segments and registers (ESP's low word from `sp`). */
static void enter_real(Dos *d, const uint16_t segs[X86_SEG_COUNT], uint16_t ip,
                       const uint32_t regs[8], uint16_t sp, uint32_t eflags)
{
    uint32_t r[8];
    memcpy(r, regs, sizeof(r));
    x86_set_reg16(r, X86_ESP, sp);
    dos_emm_enter_real(d, segs, ip, r, eflags);
}

static DpmiContext *push_context(Dos *d, const X86State *state, unsigned kind)
{
    DosDpmi *h = &d->dpmi;
    DpmiContext *c;
    if (h->depth == DPMI_DEPTH) {
        return NULL;
    }
    c = &h->contexts[h->depth++];
    c->state = *state;
    c->kind = (uint8_t)kind;
    c->call_struct = 0;
    c->rm_sp = h->rm_sp;
    c->locked_sp = h->locked_sp;
    return c;
}

/* A real-mode stack from the host's data: its top. */
static uint16_t take_rm_stack(Dos *d)
{
    uint16_t sp = d->dpmi.rm_sp;
    d->dpmi.rm_sp = (uint16_t)(sp - RM_STACK);
    return sp;
}

static void push_rm(Dos *d, uint16_t ss, uint16_t *sp, uint16_t value)
{
    *sp = (uint16_t)(*sp - 2);
    dos_poke16(d, dos_linear(ss, *sp), value);
}

/* The real-mode call structure's registers (0300h, callbacks). */
enum {
    RC_EDI = 0x00, RC_ESI = 0x04, RC_EBP = 0x08, RC_EBX = 0x10, RC_EDX = 0x14, RC_ECX = 0x18,
    RC_EAX = 0x1C, RC_FLAGS = 0x20, RC_ES = 0x22, RC_DS = 0x24, RC_FS = 0x26, RC_GS = 0x28,
    RC_IP = 0x2A, RC_CS = 0x2C, RC_SP = 0x2E, RC_SS = 0x30
};

/* Where each register is in the structure, in encoding order (ESP has
 * none: the reserved dword). */
static const uint8_t RC_REG[8] = { RC_EAX, RC_ECX, RC_EDX, RC_EBX, 0x0C, RC_EBP, RC_ESI, RC_EDI };

void dos_dpmi_call_real(Dos *d, X86State *client, unsigned kind, uint8_t vector,
                        uint32_t call_struct, unsigned stack_words)
{
    DosDpmi *h = &d->dpmi;
    uint16_t segs[X86_SEG_COUNT];
    uint32_t regs[8];
    uint16_t ss, sp, flags, cs, ip;
    unsigned i;
    DpmiContext *c = push_context(d, client, DPMI_BACK_CALL);
    if (c == NULL) {
        client->eflags |= X86_FLAG_CF;   /* too deep */
        resume(d, client);
        return;
    }
    c->call_struct = call_struct;
    for (i = 0; i < 8; i++) {
        regs[i] = dos_peek32(d, call_struct + RC_REG[i]);
    }
    flags = dos_peek16(d, call_struct + RC_FLAGS);
    ss = dos_peek16(d, call_struct + RC_SS);
    sp = dos_peek16(d, call_struct + RC_SP);
    if (ss == 0 && sp == 0) {
        ss = h->data_seg;
        sp = take_rm_stack(d);
    }
    /* parameters from the client's stack */
    for (i = stack_words; i-- > 0;) {
        uint32_t at = client->seg[X86_SS].base +
                      ((client->regs[X86_ESP] + i * 2) &
                       ((client->seg[X86_SS].attr & X86_SEG_ATTR_BIG) ? 0xFFFFFFFFu : 0xFFFFu));
        push_rm(d, ss, &sp, dos_peek16(d, at));
    }
    if (kind != 0x0301) {   /* an IRET frame; 0301h is a far call */
        push_rm(d, ss, &sp, flags);
    }
    push_rm(d, ss, &sp, BIOS_SEG);
    push_rm(d, ss, &sp, DR_DPMI_RM_BACK);
    if (kind == 0x0300) {
        dos_dpmi_real_vector(d, vector, &cs, &ip);
        flags = (uint16_t)(flags & ~(X86_FLAG_IF | X86_FLAG_TF));
    } else {
        cs = dos_peek16(d, call_struct + RC_CS);
        ip = dos_peek16(d, call_struct + RC_IP);
    }
    segs[X86_CS] = cs;
    segs[X86_SS] = ss;
    segs[X86_DS] = dos_peek16(d, call_struct + RC_DS);
    segs[X86_ES] = dos_peek16(d, call_struct + RC_ES);
    segs[X86_FS] = dos_peek16(d, call_struct + RC_FS);
    segs[X86_GS] = dos_peek16(d, call_struct + RC_GS);
    enter_real(d, segs, ip, regs, sp, flags);
}

/* An interrupt reflected to real mode: the client's registers, the IVT's
 * handler, an IRET frame back to the host. */
static void reflect(Dos *d, const X86State *client, unsigned vector)
{
    DosDpmi *h = &d->dpmi;
    uint16_t segs[X86_SEG_COUNT] = { 0, 0, 0, 0, 0, 0 };
    uint16_t sp;
    if (push_context(d, client, DPMI_BACK_REFLECT) == NULL) {
        resume(d, client);   /* too deep: the interrupt is lost */
        return;
    }
    segs[X86_SS] = h->data_seg;
    sp = take_rm_stack(d);
    push_rm(d, h->data_seg, &sp, (uint16_t)client->eflags);
    push_rm(d, h->data_seg, &sp, BIOS_SEG);
    push_rm(d, h->data_seg, &sp, DR_DPMI_RM_BACK);
    {
        uint16_t ip;
        dos_dpmi_real_vector(d, vector, &segs[X86_CS], &ip);
        enter_real(d, segs, ip, client->regs, sp, client->eflags & ~(X86_FLAG_IF | X86_FLAG_TF));
    }
}

/* Back from real mode (the RM_BACK stub). */
static X86TrapResult real_back(Dos *d)
{
    DosDpmi *h = &d->dpmi;
    const X86State *s = x86_cpu_state_const(d->cpu);
    DpmiContext *c;
    X86State client;
    unsigned i;
    if (!h->active || h->depth == 0 || h->contexts[h->depth - 1].kind == DPMI_BACK_CALLBACK ||
        h->contexts[h->depth - 1].kind == DPMI_BACK_RMINT) {
        return X86_TRAP_STOP;   /* reached by hand */
    }
    c = &h->contexts[--h->depth];
    h->rm_sp = c->rm_sp;
    client = c->state;
    if (c->kind == DPMI_BACK_REFLECT) {
        for (i = 0; i < 8; i++) {
            if (i != X86_ESP) {
                client.regs[i] = s->regs[i];
            }
        }
        client.eflags = (client.eflags & ~RESULT_FLAGS) | (s->eflags & RESULT_FLAGS);
    } else {
        for (i = 0; i < 8; i++) {
            if (i != X86_ESP) {
                dos_poke32(d, c->call_struct + RC_REG[i], s->regs[i]);
            }
        }
        dos_poke16(d, c->call_struct + RC_FLAGS, (uint16_t)s->eflags);
        dos_poke16(d, c->call_struct + RC_ES, s->seg[X86_ES].selector);
        dos_poke16(d, c->call_struct + RC_DS, s->seg[X86_DS].selector);
        dos_poke16(d, c->call_struct + RC_FS, s->seg[X86_FS].selector);
        dos_poke16(d, c->call_struct + RC_GS, s->seg[X86_GS].selector);
        client.eflags &= ~X86_FLAG_CF;
    }
    resume(d, &client);
    return X86_TRAP_CONTINUE;
}

/* ---- Interrupts and exceptions --------------------------------------------- */

static unsigned width(const Dos *d)
{
    return d->dpmi.big ? 4u : 2u;
}

/* The client as an interrupt gate found it: the general registers and
 * data segments the CPU still has, CS:EIP, EFLAGS and SS:ESP from the
 * frame on the level 0 stack (after the error code, if any). */
static void client_from_gate(Dos *d, bool has_error, uint32_t *error, X86State *client)
{
    const X86State *s = x86_cpu_state_const(d->cpu);
    unsigned w = width(d);
    uint32_t at = s->seg[X86_SS].base + s->regs[X86_ESP];
    *client = *s;
    *error = 0;
    if (has_error) {
        *error = dos_peek32(d, at) & (w == 4 ? 0xFFFFFFFFu : 0xFFFFu);
        at += w;
    }
    client->eip = w == 4 ? dos_peek32(d, at) : dos_peek16(d, at);
    client->seg[X86_CS].selector = dos_peek16(d, at + w);
    client->eflags = w == 4 ? dos_peek32(d, at + 2 * w)
                            : (s->eflags & 0xFFFF0000u) | dos_peek16(d, at + 2 * w);
    client->regs[X86_ESP] = w == 4 ? dos_peek32(d, at + 3 * w) : dos_peek16(d, at + 3 * w);
    client->seg[X86_SS].selector = dos_peek16(d, at + 4 * w);
}

/* Pushes `value` on the client's stack (`state`: its SS and ESP). */
static void push_client(Dos *d, X86State *state, uint32_t value)
{
    unsigned w = width(d);
    uint16_t ss = state->seg[X86_SS].selector;
    bool big = selector_big(d, ss);
    uint32_t esp = state->regs[X86_ESP] - w;
    if (!big) {
        esp = (state->regs[X86_ESP] & 0xFFFF0000u) | (esp & 0xFFFF);
    }
    if (w == 4) {
        dos_poke32(d, dos_dpmi_selector_base(d, ss) + (big ? esp : esp & 0xFFFF), value);
    } else {
        dos_poke16(d, dos_dpmi_selector_base(d, ss) + (big ? esp : esp & 0xFFFF), value);
    }
    state->regs[X86_ESP] = esp;
}

/* Calls the client's handler sel:off as an interrupt, on its stack. */
static void call_handler(Dos *d, X86State *client, uint16_t sel, uint32_t off)
{
    push_client(d, client, client->eflags);
    push_client(d, client, client->seg[X86_CS].selector);
    push_client(d, client, client->eip);
    client->eflags &= ~(X86_FLAG_IF | X86_FLAG_TF | X86_FLAG_NT);
    client->seg[X86_CS].selector = sel;
    client->eip = off;
    resume(d, client);
}

static bool is_default(const Dos *d, unsigned vector)
{
    return d->dpmi.pm_sel[vector] == G_CODE3 &&
           d->dpmi.pm_off[vector] == DR_DPMI_DEFAULT + vector * 7u;
}

/* An interrupt for the client: its handler, or real mode's. */
static void interrupt(Dos *d, X86State *client, unsigned vector)
{
    if (is_default(d, vector)) {
        reflect(d, client, vector);
    } else {
        call_handler(d, client, d->dpmi.pm_sel[vector], d->dpmi.pm_off[vector]);
    }
}

/* Ends the client: unhandled exception. The program ends with 255. */
static void abort_client(Dos *d, X86State *client, unsigned vector, uint32_t error)
{
    char text[96];
    snprintf(text, sizeof(text), "\r\nDPMI: exception %02Xh (error %04Xh) at %04X:%08X\r\n",
             vector, (unsigned)error, client->seg[X86_CS].selector, (unsigned)client->eip);
    dos_console_message(d, text);
    x86_set_reg16(client->regs, X86_EAX, 0x4CFF);
    reflect(d, client, 0x21);
}

/* An exception with a handler from 0203h: called on the locked stack with
 * DPMI's exception frame; it returns (RETF) to EXC_BACK. */
static void call_exception(Dos *d, X86State *client, unsigned vector, uint32_t error)
{
    DosDpmi *h = &d->dpmi;
    X86State call = *client;
    call.seg[X86_SS].selector = G_STACK3;
    call.regs[X86_ESP] = h->locked_sp;
    h->locked_sp -= PM_STACK;
    push_client(d, &call, client->seg[X86_SS].selector);
    push_client(d, &call, client->regs[X86_ESP]);
    push_client(d, &call, client->eflags);
    push_client(d, &call, client->seg[X86_CS].selector);
    push_client(d, &call, client->eip);
    push_client(d, &call, error);
    push_client(d, &call, G_CODE3);
    push_client(d, &call, DR_DPMI_EXC_BACK);
    call.seg[X86_CS].selector = h->exc_sel[vector];
    call.eip = h->exc_off[vector];
    call.eflags &= ~(X86_FLAG_IF | X86_FLAG_TF);
    resume(d, &call);
}

static bool has_error_code(unsigned vector)
{
    return vector == 8 || (vector >= 10 && vector <= 14) || vector == 17;
}

static X86TrapResult gate(Dos *d)
{
    DosDpmi *h = &d->dpmi;
    unsigned vector;
    X86InterruptKind kind;
    uint32_t error;
    X86State client;
    x86_cpu_last_interrupt(d->cpu, &vector, &kind);
    client_from_gate(d, kind == X86_INT_EXCEPTION && has_error_code(vector), &error, &client);
    if (kind == X86_INT_EXCEPTION) {
        if (vector < 32 && h->exc_sel[vector] != 0) {
            call_exception(d, &client, vector, error);
        } else if (vector < 8) {
            interrupt(d, &client, vector);
        } else {
            abort_client(d, &client, vector, error);
        }
        return X86_TRAP_CONTINUE;
    }
    if (kind == X86_INT_SOFTWARE && vector == 0x31) {
        if (dos_dpmi_int31(d, &client) == DOS_DPMI_DONE) {
            resume(d, &client);
        }
        return X86_TRAP_CONTINUE;
    }
    if (kind == X86_INT_SOFTWARE && vector == 0x2F &&
        x86_reg16(client.regs, X86_EAX) == 0x1686) {
        x86_set_reg16(client.regs, X86_EAX, 0);   /* in protected mode */
        resume(d, &client);
        return X86_TRAP_CONTINUE;
    }
    interrupt(d, &client, vector);
    return X86_TRAP_CONTINUE;
}

/* A default handler (level 3, reached by chaining): the vector the stub
 * pushed, then an interrupt frame to go back through. */
static X86TrapResult default_handler(Dos *d)
{
    const X86State *s = x86_cpu_state_const(d->cpu);
    unsigned w = width(d);
    uint32_t at = s->seg[X86_SS].base +
                  (s->regs[X86_ESP] & ((s->seg[X86_SS].attr & X86_SEG_ATTR_BIG) ? 0xFFFFFFFFu
                                                                               : 0xFFFFu));
    X86State client = *s;
    unsigned vector = dos_peek16(d, at) & 0xFF;
    client.eip = w == 4 ? dos_peek32(d, at + w) : dos_peek16(d, at + w);
    client.seg[X86_CS].selector = dos_peek16(d, at + 2 * w);
    client.eflags = w == 4 ? dos_peek32(d, at + 3 * w)
                           : (s->eflags & 0xFFFF0000u) | dos_peek16(d, at + 3 * w);
    client.regs[X86_ESP] += 4 * w;
    reflect(d, &client, vector);
    return X86_TRAP_CONTINUE;
}

/* An exception handler returned (RETF to EXC_BACK): the frame it may have
 * changed tells where the client goes on. */
static X86TrapResult exception_back(Dos *d)
{
    const X86State *s = x86_cpu_state_const(d->cpu);
    unsigned w = width(d);
    uint32_t at = s->seg[X86_SS].base + s->regs[X86_ESP] + w;   /* past the error code */
    X86State client = *s;
    client.eip = w == 4 ? dos_peek32(d, at) : dos_peek16(d, at);
    client.seg[X86_CS].selector = dos_peek16(d, at + w);
    client.eflags = w == 4 ? dos_peek32(d, at + 2 * w)
                           : (s->eflags & 0xFFFF0000u) | dos_peek16(d, at + 2 * w);
    client.regs[X86_ESP] = w == 4 ? dos_peek32(d, at + 3 * w) : dos_peek16(d, at + 3 * w);
    client.seg[X86_SS].selector = dos_peek16(d, at + 4 * w);
    d->dpmi.locked_sp += PM_STACK;
    resume(d, &client);
    return X86_TRAP_CONTINUE;
}

/* ---- Interrupts from real mode to the client's handlers ------------------------ */

void dos_dpmi_real_vector(Dos *d, unsigned vector, uint16_t *segment, uint16_t *offset)
{
    int i = rm_int_index(vector);
    if (i >= 0 && d->dpmi.rm_hooked[i]) {
        *segment = d->dpmi.rm_saved_seg[i];
        *offset = d->dpmi.rm_saved_off[i];
    } else {
        *segment = dos_peek16(d, vector * 4u + 2);
        *offset = dos_peek16(d, vector * 4u);
    }
}

void dos_dpmi_set_real_vector(Dos *d, unsigned vector, uint16_t segment, uint16_t offset)
{
    int i = rm_int_index(vector);
    if (i >= 0 && d->dpmi.rm_hooked[i]) {   /* behind the host's stub */
        d->dpmi.rm_saved_seg[i] = segment;
        d->dpmi.rm_saved_off[i] = offset;
    } else {
        dos_poke16(d, vector * 4u + 2, segment);
        dos_poke16(d, vector * 4u, offset);
    }
}

/* The IVT gives interrupt `i` (an index) back to what it had. */
static void rm_unhook(Dos *d, unsigned i)
{
    DosDpmi *h = &d->dpmi;
    unsigned vector = RM_INT_VECTORS[i];
    h->rm_hooked[i] = false;
    dos_poke16(d, vector * 4u + 2, h->rm_saved_seg[i]);
    dos_poke16(d, vector * 4u, h->rm_saved_off[i]);
}

void dos_dpmi_vector_changed(Dos *d, unsigned vector)
{
    DosDpmi *h = &d->dpmi;
    int i = rm_int_index(vector);
    if (i < 0) {
        return;
    }
    if (!is_default(d, vector) && !h->rm_hooked[i]) {
        h->rm_saved_seg[i] = dos_peek16(d, vector * 4u + 2);
        h->rm_saved_off[i] = dos_peek16(d, vector * 4u);
        h->rm_hooked[i] = true;
        dos_poke16(d, vector * 4u + 2, BIOS_SEG);
        dos_poke16(d, vector * 4u, (uint16_t)(DR_DPMI_RM_INT + (unsigned)i * 6u));
    } else if (is_default(d, vector) && h->rm_hooked[i]) {
        rm_unhook(d, (unsigned)i);
    }
}

/* An interrupt came in real mode to the host's stub (its index pushed over the CPU's
 * frame): the client's handler is called in protected mode, on the locked stack, with an
 * interrupt frame back to RMINT_BACK. */
static X86TrapResult rm_interrupt(Dos *d)
{
    DosDpmi *h = &d->dpmi;
    const X86State *s = x86_cpu_state_const(d->cpu);
    X86State rm = *s, pm = *s;
    unsigned i, vector;
    uint16_t sp = (uint16_t)s->regs[X86_ESP];
    i = dos_peek16(d, dos_linear(s->seg[X86_SS].selector, sp));
    x86_set_reg16(rm.regs, X86_ESP, (uint16_t)(sp + 2));
    if (i >= DPMI_RM_INTS || push_context(d, &rm, DPMI_BACK_RMINT) == NULL) {
        return X86_TRAP_STOP;
    }
    vector = RM_INT_VECTORS[i];
    load_tables(d, &pm);
    pm.seg[X86_DS].selector = G_STACK3;
    pm.seg[X86_ES].selector = G_STACK3;
    pm.seg[X86_FS].selector = 0;
    pm.seg[X86_GS].selector = 0;
    pm.seg[X86_SS].selector = G_STACK3;
    pm.regs[X86_ESP] = h->locked_sp;
    h->locked_sp -= PM_STACK;
    pm.eflags = (s->eflags & ~(X86_FLAG_IF | X86_FLAG_TF | X86_FLAG_NT | X86_FLAG_VM)) |
                X86_FLAG_IOPL;
    push_client(d, &pm, pm.eflags);
    push_client(d, &pm, G_CODE3);
    push_client(d, &pm, DR_DPMI_RMINT_BACK);
    pm.seg[X86_CS].selector = h->pm_sel[vector];
    pm.eip = h->pm_off[vector];
    resume(d, &pm);
    x86_cpu_load_segment(d->cpu, X86_DS, G_STACK3);
    x86_cpu_load_segment(d->cpu, X86_ES, G_STACK3);
    x86_cpu_load_segment(d->cpu, X86_FS, 0);
    x86_cpu_load_segment(d->cpu, X86_GS, 0);
    return X86_TRAP_CONTINUE;
}

/* The handler returned (IRET to RMINT_BACK): real mode as it was, through the CPU's frame
 * (IRET). */
static X86TrapResult rmint_back(Dos *d)
{
    DosDpmi *h = &d->dpmi;
    const DpmiContext *c;
    uint16_t segs[X86_SEG_COUNT], ip, sp, flags;
    unsigned r;
    if (h->depth == 0 || h->contexts[h->depth - 1].kind != DPMI_BACK_RMINT) {
        return X86_TRAP_STOP;
    }
    c = &h->contexts[--h->depth];
    h->locked_sp = c->locked_sp;
    h->rm_sp = c->rm_sp;
    for (r = 0; r < X86_SEG_COUNT; r++) {
        segs[r] = c->state.seg[r].selector;
    }
    sp = (uint16_t)c->state.regs[X86_ESP];
    ip = dos_peek16(d, dos_linear(segs[X86_SS], sp));
    segs[X86_CS] = dos_peek16(d, dos_linear(segs[X86_SS], (uint16_t)(sp + 2)));
    flags = dos_peek16(d, dos_linear(segs[X86_SS], (uint16_t)(sp + 4)));
    enter_real(d, segs, ip, c->state.regs, (uint16_t)(sp + 6),
               (c->state.eflags & 0xFFFF0000u) | flags);
    return X86_TRAP_CONTINUE;
}

/* ---- Real-mode callbacks ------------------------------------------------------- */

uint16_t dos_dpmi_alloc_callback(Dos *d, uint16_t proc_sel, uint32_t proc_off,
                                 uint16_t struct_sel, uint32_t struct_off)
{
    unsigned i;
    for (i = 0; i < DPMI_CALLBACKS; i++) {
        DpmiCallback *cb = &d->dpmi.callbacks[i];
        if (!cb->used) {
            cb->used = true;
            cb->proc_sel = proc_sel;
            cb->proc_off = proc_off;
            cb->struct_sel = struct_sel;
            cb->struct_off = struct_off;
            return (uint16_t)(DR_DPMI_CALLBACKS + i * 6u);
        }
    }
    return 0;
}

bool dos_dpmi_free_callback(Dos *d, uint16_t segment, uint16_t offset)
{
    unsigned i = (unsigned)(offset - DR_DPMI_CALLBACKS) / 6u;
    if (segment != BIOS_SEG || offset < DR_DPMI_CALLBACKS || i >= DPMI_CALLBACKS ||
        (offset - DR_DPMI_CALLBACKS) % 6u != 0 || !d->dpmi.callbacks[i].used) {
        return false;
    }
    d->dpmi.callbacks[i].used = false;
    return true;
}

/* Real-mode code called callback `i`: its registers into the structure,
 * the procedure called in protected mode on the locked stack. */
static X86TrapResult callback(Dos *d, unsigned i)
{
    DosDpmi *h = &d->dpmi;
    const DpmiCallback *cb = &h->callbacks[i];
    const X86State *s = x86_cpu_state_const(d->cpu);
    X86State pm = *s;
    uint32_t rc;
    unsigned r;
    uint16_t stack;
    if (!h->active || !cb->used || push_context(d, s, DPMI_BACK_CALLBACK) == NULL) {
        return X86_TRAP_STOP;
    }
    rc = dos_dpmi_selector_base(d, cb->struct_sel) + cb->struct_off;
    for (r = 0; r < 8; r++) {
        if (r != X86_ESP) {
            dos_poke32(d, rc + RC_REG[r], s->regs[r]);
        }
    }
    dos_poke16(d, rc + RC_FLAGS, (uint16_t)s->eflags);
    dos_poke16(d, rc + RC_ES, s->seg[X86_ES].selector);
    dos_poke16(d, rc + RC_DS, s->seg[X86_DS].selector);
    dos_poke16(d, rc + RC_FS, s->seg[X86_FS].selector);
    dos_poke16(d, rc + RC_GS, s->seg[X86_GS].selector);
    dos_poke16(d, rc + RC_IP, (uint16_t)(s->eip - 4));   /* the callback's own address */
    dos_poke16(d, rc + RC_CS, s->seg[X86_CS].selector);
    dos_poke16(d, rc + RC_SP, (uint16_t)s->regs[X86_ESP]);
    dos_poke16(d, rc + RC_SS, s->seg[X86_SS].selector);
    stack = dos_dpmi_segment_selector(d, s->seg[X86_SS].selector);
    load_tables(d, &pm);
    pm.seg[X86_DS].selector = stack;
    pm.seg[X86_ES].selector = cb->struct_sel;
    pm.seg[X86_FS].selector = 0;
    pm.seg[X86_GS].selector = 0;
    pm.regs[X86_ESI] = s->regs[X86_ESP] & 0xFFFF;
    pm.regs[X86_EDI] = cb->struct_off;
    pm.seg[X86_SS].selector = G_STACK3;
    pm.regs[X86_ESP] = h->locked_sp;
    h->locked_sp -= PM_STACK;
    pm.eflags = (s->eflags & ~(X86_FLAG_IF | X86_FLAG_TF | X86_FLAG_NT | X86_FLAG_VM)) |
                X86_FLAG_IOPL;
    push_client(d, &pm, pm.eflags);
    push_client(d, &pm, G_CODE3);
    push_client(d, &pm, DR_DPMI_CB_BACK);
    pm.seg[X86_CS].selector = cb->proc_sel;
    pm.eip = cb->proc_off;
    resume(d, &pm);
    x86_cpu_load_segment(d->cpu, X86_DS, stack);
    x86_cpu_load_segment(d->cpu, X86_ES, cb->struct_sel);
    x86_cpu_load_segment(d->cpu, X86_FS, 0);
    x86_cpu_load_segment(d->cpu, X86_GS, 0);
    return X86_TRAP_CONTINUE;
}

/* The procedure returned (IRET to CB_BACK): real mode goes on with the
 * structure ES:(E)DI points to. */
static X86TrapResult callback_back(Dos *d)
{
    DosDpmi *h = &d->dpmi;
    const X86State *s = x86_cpu_state_const(d->cpu);
    uint32_t rc = s->seg[X86_ES].base + (d->dpmi.big ? s->regs[X86_EDI]
                                                     : s->regs[X86_EDI] & 0xFFFF);
    uint16_t segs[X86_SEG_COUNT];
    uint32_t regs[8];
    unsigned r;
    if (h->depth == 0 || h->contexts[h->depth - 1].kind != DPMI_BACK_CALLBACK) {
        return X86_TRAP_STOP;
    }
    h->depth--;
    h->locked_sp = h->contexts[h->depth].locked_sp;
    for (r = 0; r < 8; r++) {
        regs[r] = dos_peek32(d, rc + RC_REG[r]);
    }
    segs[X86_ES] = dos_peek16(d, rc + RC_ES);
    segs[X86_CS] = dos_peek16(d, rc + RC_CS);
    segs[X86_SS] = dos_peek16(d, rc + RC_SS);
    segs[X86_DS] = dos_peek16(d, rc + RC_DS);
    segs[X86_FS] = dos_peek16(d, rc + RC_FS);
    segs[X86_GS] = dos_peek16(d, rc + RC_GS);
    enter_real(d, segs, dos_peek16(d, rc + RC_IP), regs, dos_peek16(d, rc + RC_SP),
               dos_peek16(d, rc + RC_FLAGS));
    return X86_TRAP_CONTINUE;
}

/* ---- Raw mode switches (0306h) -------------------------------------------------- */

/* Real to protected: AX = DS, CX = ES, DX = SS, (E)BX = (E)SP, SI = CS,
 * (E)DI = (E)IP. */
static X86TrapResult raw_to_protected(Dos *d)
{
    X86State *s = x86_cpu_state(d->cpu);
    X86State pm = *s;
    if (!d->dpmi.active) {
        return X86_TRAP_STOP;
    }
    load_tables(d, &pm);
    pm.seg[X86_CS].selector = (uint16_t)s->regs[X86_ESI];
    pm.seg[X86_SS].selector = (uint16_t)s->regs[X86_EDX];
    pm.regs[X86_ESP] = d->dpmi.big ? s->regs[X86_EBX] : s->regs[X86_EBX] & 0xFFFF;
    pm.eip = d->dpmi.big ? s->regs[X86_EDI] : s->regs[X86_EDI] & 0xFFFF;
    pm.eflags |= X86_FLAG_IOPL;
    resume(d, &pm);
    x86_cpu_load_segment(d->cpu, X86_DS, (uint16_t)s->regs[X86_EAX]);
    x86_cpu_load_segment(d->cpu, X86_ES, (uint16_t)s->regs[X86_ECX]);
    x86_cpu_load_segment(d->cpu, X86_FS, 0);
    x86_cpu_load_segment(d->cpu, X86_GS, 0);
    return X86_TRAP_CONTINUE;
}

/* Protected to real: the same registers with real-mode values. */
static X86TrapResult raw_to_real(Dos *d)
{
    const X86State *s = x86_cpu_state_const(d->cpu);
    uint16_t segs[X86_SEG_COUNT];
    segs[X86_ES] = (uint16_t)s->regs[X86_ECX];
    segs[X86_CS] = (uint16_t)s->regs[X86_ESI];
    segs[X86_SS] = (uint16_t)s->regs[X86_EDX];
    segs[X86_DS] = (uint16_t)s->regs[X86_EAX];
    segs[X86_FS] = 0;
    segs[X86_GS] = 0;
    enter_real(d, segs, (uint16_t)s->regs[X86_EDI], s->regs, (uint16_t)s->regs[X86_EBX],
               s->eflags);
    return X86_TRAP_CONTINUE;
}

/* ---- The mode switch ------------------------------------------------------------ */

/* A selector for a real-mode segment of `limit` bytes. */
static uint16_t new_segment(Dos *d, uint16_t segment, uint32_t limit, unsigned attr)
{
    uint16_t selector = dos_dpmi_alloc_descriptors(d, 1);
    dos_dpmi_set_segment(d, selector, (uint32_t)segment << 4, limit, attr);
    return selector;
}

static X86TrapResult mode_switch(Dos *d)
{
    DosDpmi *h = &d->dpmi;
    X86State *s = x86_cpu_state(d->cpu);
    uint16_t ss = s->seg[X86_SS].selector, sp = (uint16_t)x86_reg16(s->regs, X86_ESP);
    uint16_t ip = dos_peek16(d, dos_linear(ss, sp));
    uint16_t cs = dos_peek16(d, dos_linear(ss, sp + 2u));
    uint16_t ds = s->seg[X86_DS].selector, env;
    uint16_t cs_sel, ds_sel, ss_sel, psp_sel;
    bool big = (s->regs[X86_EAX] & 1) != 0;
    X86State pm;
    if (h->active || !build_host(d, big)) {
        s->eflags |= X86_FLAG_CF;   /* the stub's RETF goes back to the caller */
        return X86_TRAP_CONTINUE;
    }
    h->active = true;
    h->big = big;
    h->psp = d->psp;
    h->data_seg = s->seg[X86_ES].selector;
    h->rm_sp = (uint16_t)(DATA_PARAS * 16u);
    sp = (uint16_t)(sp + 4);   /* the far return */
    cs_sel = new_segment(d, cs, 0xFFFF, 0x00FA);
    ds_sel = new_segment(d, ds, 0xFFFF, 0x00F2);
    ss_sel = ss == ds ? ds_sel : new_segment(d, ss, 0xFFFF, 0x00F2);
    psp_sel = new_segment(d, d->psp, 0xFF, 0x00F2);
    env = dos_peek16(d, dos_linear(d->psp, 0x2C));
    h->env_segment = env;
    if (env != 0) {
        uint32_t size = (uint32_t)dos_peek16(d, dos_linear(env - 1u, 3)) * 16u;
        dos_poke16(d, dos_linear(d->psp, 0x2C), new_segment(d, env, size - 1, 0x00F2));
    }
    bios_set_a20(d->bios, true);
    pm = *s;
    load_tables(d, &pm);
    pm.seg[X86_CS].selector = cs_sel;
    pm.seg[X86_SS].selector = ss_sel;
    pm.eip = ip;
    pm.regs[X86_ESP] = sp;
    pm.eflags = (s->eflags & ~(X86_FLAG_CF | X86_FLAG_NT | X86_FLAG_TF | X86_FLAG_VM)) |
                X86_FLAG_IOPL;
    resume(d, &pm);
    x86_cpu_load_segment(d->cpu, X86_DS, ds_sel);
    x86_cpu_load_segment(d->cpu, X86_ES, psp_sel);
    x86_cpu_load_segment(d->cpu, X86_FS, 0);
    x86_cpu_load_segment(d->cpu, X86_GS, 0);
    return X86_TRAP_CONTINUE;
}

/* ---- The DOS's side ---------------------------------------------------------------- */

void dos_dpmi_process_ended(Dos *d, uint16_t psp)
{
    DosDpmi *h = &d->dpmi;
    unsigned i;
    if (!h->active || psp != h->psp) {
        return;
    }
    if (h->env_segment != 0) {
        dos_poke16(d, dos_linear(psp, 0x2C), h->env_segment);
    }
    for (i = 0; i < DPMI_RM_INTS; i++) {   /* the IVT as it was */
        if (h->rm_hooked[i]) {
            rm_unhook(d, i);
        }
    }
    for (i = 1; i <= DOS_XMS_HANDLES; i++) {
        DosXblock *b = dos_xmem_block(d, i);
        if (b != NULL && b->dpmi) {
            b->locks = 0;
            dos_xmem_free(d, i);
        }
    }
    memset(h, 0, sizeof(*h));
}

DosStatus dos_int2f_dpmi(Dos *d, DosFrame *f)
{
    switch (dos_r8(f, X86_AL)) {
    case 0x80:   /* release the time slice: done */
        dos_set_r8(f, X86_AL, 0);
        break;
    case 0x87:
        if (d->xmem.end > d->xmem.base && !d->sys.without_dpmi) {
            dos_set_r16(f, X86_EAX, 0);
            dos_set_r16(f, X86_EBX, 1);   /* 32-bit clients */
            dos_set_r8(f, X86_CL, 3);     /* a 386 */
            dos_set_r16(f, X86_EDX, DPMI_VERSION);
            dos_set_r16(f, X86_ESI, DATA_PARAS);
            f->r.es = BIOS_SEG;
            dos_set_r16(f, X86_EDI, DR_DPMI_SWITCH);
        }
        break;
    default:
        break;
    }
    return DOS_DONE;
}

X86TrapResult dos_dpmi_trap(Dos *d, uint16_t number)
{
    if (number >= DOS_TRAP_DPMI_CALLBACK && number < DOS_TRAP_DPMI_CALLBACK + DPMI_CALLBACKS) {
        return callback(d, number - DOS_TRAP_DPMI_CALLBACK);
    }
    if (!d->dpmi.active && number != DOS_TRAP_DPMI_SWITCH) {
        return X86_TRAP_STOP;
    }
    switch (number) {
    case DOS_TRAP_DPMI_SWITCH:   return mode_switch(d);
    case DOS_TRAP_DPMI_RM_BACK:  return real_back(d);
    case DOS_TRAP_DPMI_GATE:     return gate(d);
    case DOS_TRAP_DPMI_EXC_BACK: return exception_back(d);
    case DOS_TRAP_DPMI_CB_BACK:  return callback_back(d);
    case DOS_TRAP_DPMI_DEFAULT:  return default_handler(d);
    case DOS_TRAP_DPMI_RAW_RM:   return raw_to_protected(d);
    case DOS_TRAP_DPMI_RAW_PM:   return raw_to_real(d);
    case DOS_TRAP_DPMI_RM_INT:   return rm_interrupt(d);
    case DOS_TRAP_DPMI_RMINT_BACK: return rmint_back(d);
    default:                     return X86_TRAP_STOP;
    }
}

/* Writes the host's stubs into the ROM (with the DOS's, at boot). */
void dos_dpmi_install(Dos *d)
{
    uint8_t *rom = d->m->rom;
    unsigned i;
    static const struct { uint16_t at, trap; uint8_t then; } STUBS[] = {
        { DR_DPMI_SWITCH, DOS_TRAP_DPMI_SWITCH, 0xCB },    /* RETF: the switch failed */
        { DR_DPMI_RM_BACK, DOS_TRAP_DPMI_RM_BACK, 0xF4 },
        { DR_DPMI_RAW_RM, DOS_TRAP_DPMI_RAW_RM, 0xF4 },
        { DR_DPMI_GATE, DOS_TRAP_DPMI_GATE, 0xCF },
        { DR_DPMI_EXC_BACK, DOS_TRAP_DPMI_EXC_BACK, 0xF4 },
        { DR_DPMI_CB_BACK, DOS_TRAP_DPMI_CB_BACK, 0xF4 },
        { DR_DPMI_RAW_PM, DOS_TRAP_DPMI_RAW_PM, 0xF4 },
        { DR_DPMI_RMINT_BACK, DOS_TRAP_DPMI_RMINT_BACK, 0xF4 },
    };
    for (i = 0; i < CORE_ARRAY_COUNT(STUBS); i++) {
        uint8_t *p = rom + STUBS[i].at;
        p[0] = 0x0F;
        p[1] = 0x3F;
        p[2] = (uint8_t)STUBS[i].trap;
        p[3] = (uint8_t)(STUBS[i].trap >> 8);
        p[4] = STUBS[i].then;
    }
    rom[DR_DPMI_SAVE_RM] = 0xCB;
    rom[DR_DPMI_SAVE_PM] = 0xCB;
    for (i = 0; i < DPMI_CALLBACKS; i++) {
        uint8_t *p = rom + DR_DPMI_CALLBACKS + i * 6u;
        p[0] = 0x0F;
        p[1] = 0x3F;
        p[2] = (uint8_t)(DOS_TRAP_DPMI_CALLBACK + i);
        p[3] = (uint8_t)((DOS_TRAP_DPMI_CALLBACK + i) >> 8);
        p[4] = 0xF4;
    }
    for (i = 0; i < DPMI_RM_INTS; i++) {   /* real mode: push imm8 (the index); trap */
        uint8_t *p = rom + DR_DPMI_RM_INT + i * 6u;
        p[0] = 0x6A;
        p[1] = (uint8_t)i;
        p[2] = 0x0F;
        p[3] = 0x3F;
        p[4] = (uint8_t)DOS_TRAP_DPMI_RM_INT;
        p[5] = (uint8_t)(DOS_TRAP_DPMI_RM_INT >> 8);
    }
    for (i = 0; i < 256; i++) {   /* push imm8; trap; iret */
        uint8_t *p = rom + DR_DPMI_DEFAULT + i * 7u;
        p[0] = 0x6A;
        p[1] = (uint8_t)i;
        p[2] = 0x0F;
        p[3] = 0x3F;
        p[4] = (uint8_t)DOS_TRAP_DPMI_DEFAULT;
        p[5] = (uint8_t)(DOS_TRAP_DPMI_DEFAULT >> 8);
        p[6] = 0xCF;
    }
    x86_memmap_touch(&d->m->memory, PC_ROM_BASE + DR_DPMI_SWITCH, DR_END - DR_DPMI_SWITCH);
    memset(&d->dpmi, 0, sizeof(d->dpmi));
}
