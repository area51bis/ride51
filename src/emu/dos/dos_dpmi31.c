/*
 * emu/dos/dos_dpmi31.c - The DPMI host's services: INT 31h, DPMI 0.9
 * (07 §7, D-018).
 *
 * Each service works on the client's registers as the host will resume
 * them: results in the registers, CF clear, or CF set with an error code
 * in AX (DPMI 1.0's codes, which 0.9 clients ignore). Offsets are 16 bits
 * for 16-bit clients and 32 for 32-bit ones. Descriptors are changed in
 * the host's LDT byte by byte, as a client sees them; memory blocks are
 * the DOS's extended memory (dos_xmem.c), linear addresses being physical
 * (no paging).
 */
#include "emu/dos/dos_internal.h"

#include <string.h>

/* DPMI 1.0 error codes. */
enum {
    PE_UNSUPPORTED = 0x8001, PE_DESCRIPTOR = 0x8011, PE_LINEAR = 0x8012,
    PE_CALLBACK = 0x8015, PE_HANDLE = 0x8016, PE_VALUE = 0x8021, PE_SELECTOR = 0x8022,
    PE_INVALID_HANDLE = 0x8023, PE_INVALID_CALLBACK = 0x8024
};

typedef struct Call {
    Dos      *d;
    X86State *s;
    bool      big;
} Call;

typedef unsigned (*Service)(Call *c);   /* DOS_DPMI_DONE or DOS_DPMI_REFLECTED */

static unsigned r16(const Call *c, unsigned r)
{
    return x86_reg16(c->s->regs, r);
}

static void set16(Call *c, unsigned r, unsigned v)
{
    x86_set_reg16(c->s->regs, r, v);
}

/* EDX or DX, EDI or DI, ESI or SI: offsets of the client's size. */
static uint32_t offset_of(const Call *c, unsigned r)
{
    return c->big ? c->s->regs[r] : x86_reg16(c->s->regs, r);
}

static void set_offset(Call *c, unsigned r, uint32_t v)
{
    if (c->big) {
        c->s->regs[r] = v;
    } else {
        set16(c, r, v);
    }
}

static unsigned ok(Call *c)
{
    c->s->eflags &= ~X86_FLAG_CF;
    return DOS_DPMI_DONE;
}

static unsigned fail(Call *c, unsigned code)
{
    set16(c, X86_EAX, code);
    c->s->eflags |= X86_FLAG_CF;
    return DOS_DPMI_DONE;
}

/* ES:(E)DI as a linear address. */
static uint32_t es_di(const Call *c)
{
    return c->s->seg[X86_ES].base + offset_of(c, X86_EDI);
}

/* ---- Descriptors (0000h-000Dh) ------------------------------------------- */

static unsigned alloc_descriptors(Call *c)
{
    uint16_t selector = dos_dpmi_alloc_descriptors(c->d, r16(c, X86_ECX));
    if (selector == 0) {
        return fail(c, PE_DESCRIPTOR);
    }
    set16(c, X86_EAX, selector);
    return ok(c);
}

static unsigned free_descriptor(Call *c)
{
    return dos_dpmi_free_descriptor(c->d, (uint16_t)r16(c, X86_EBX)) ? ok(c)
                                                                    : fail(c, PE_SELECTOR);
}

static unsigned segment_to_descriptor(Call *c)
{
    uint16_t selector = dos_dpmi_segment_selector(c->d, (uint16_t)r16(c, X86_EBX));
    if (selector == 0) {
        return fail(c, PE_DESCRIPTOR);
    }
    set16(c, X86_EAX, selector);
    return ok(c);
}

static unsigned selector_increment(Call *c)
{
    set16(c, X86_EAX, 8);
    return ok(c);
}

/* The descriptor of BX, if the client owns it. */
static bool descriptor(Call *c, uint32_t *at)
{
    uint16_t selector = (uint16_t)r16(c, X86_EBX);
    if (!dos_dpmi_descriptor_ok(c->d, selector)) {
        return false;
    }
    *at = dos_dpmi_descriptor_at(c->d, selector);
    return true;
}

static unsigned get_base(Call *c)
{
    uint32_t at, base;
    if (!descriptor(c, &at)) {
        return fail(c, PE_SELECTOR);
    }
    base = dos_dpmi_selector_base(c->d, (uint16_t)r16(c, X86_EBX));
    set16(c, X86_ECX, base >> 16);
    set16(c, X86_EDX, base & 0xFFFF);
    return ok(c);
}

static unsigned set_base(Call *c)
{
    uint32_t at, base = (uint32_t)r16(c, X86_ECX) << 16 | r16(c, X86_EDX);
    if (!descriptor(c, &at)) {
        return fail(c, PE_SELECTOR);
    }
    dos_poke16(c->d, at + 2, base & 0xFFFF);
    dos_poke8(c->d, at + 4, (base >> 16) & 0xFF);
    dos_poke8(c->d, at + 7, base >> 24);
    return ok(c);
}

static unsigned set_limit(Call *c)
{
    uint32_t at, limit = (uint32_t)r16(c, X86_ECX) << 16 | r16(c, X86_EDX);
    uint8_t high;
    if (!descriptor(c, &at)) {
        return fail(c, PE_SELECTOR);
    }
    high = (uint8_t)(dos_peek8(c->d, at + 6) & 0x70);
    if (limit > 0xFFFFFu) {
        if ((limit & 0xFFF) != 0xFFF) {
            return fail(c, PE_VALUE);   /* above 1 MB the limit is in pages */
        }
        limit >>= 12;
        high |= 0x80;
    }
    dos_poke16(c->d, at, limit & 0xFFFF);
    dos_poke8(c->d, at + 6, high | ((limit >> 16) & 0x0F));
    return ok(c);
}

/* Access rights a client may set: present, level 3, code or data. */
static bool rights_ok(unsigned access)
{
    return (access & 0x70) == 0x70;
}

static unsigned set_rights(Call *c)
{
    uint32_t at;
    unsigned access = c->s->regs[X86_ECX] & 0xFF, extra = (c->s->regs[X86_ECX] >> 8) & 0xD0;
    if (!descriptor(c, &at)) {
        return fail(c, PE_SELECTOR);
    }
    if (!rights_ok(access)) {
        return fail(c, PE_VALUE);
    }
    dos_poke8(c->d, at + 5, access);
    dos_poke8(c->d, at + 6, extra | (dos_peek8(c->d, at + 6) & 0x0F));
    return ok(c);
}

static unsigned create_alias(Call *c)
{
    uint32_t at, to;
    uint16_t alias;
    if (!descriptor(c, &at)) {
        return fail(c, PE_SELECTOR);
    }
    alias = dos_dpmi_alloc_descriptors(c->d, 1);
    if (alias == 0) {
        return fail(c, PE_DESCRIPTOR);
    }
    to = dos_dpmi_descriptor_at(c->d, alias);
    dos_poke32(c->d, to, dos_peek32(c->d, at));
    dos_poke32(c->d, to + 4, dos_peek32(c->d, at + 4));
    dos_poke8(c->d, to + 5, 0xF2);   /* present, level 3, writable data */
    set16(c, X86_EAX, alias);
    return ok(c);
}

static unsigned get_descriptor(Call *c)
{
    uint32_t at;
    if (!descriptor(c, &at)) {
        return fail(c, PE_SELECTOR);
    }
    dos_poke32(c->d, es_di(c), dos_peek32(c->d, at));
    dos_poke32(c->d, es_di(c) + 4, dos_peek32(c->d, at + 4));
    return ok(c);
}

static unsigned set_descriptor(Call *c)
{
    uint32_t at, hi = dos_peek32(c->d, es_di(c) + 4);
    if (!descriptor(c, &at)) {
        return fail(c, PE_SELECTOR);
    }
    if ((hi & 0x8000) && !rights_ok((hi >> 8) & 0xFF)) {
        return fail(c, PE_VALUE);
    }
    dos_poke32(c->d, at, dos_peek32(c->d, es_di(c)));
    dos_poke32(c->d, at + 4, hi);
    return ok(c);
}

static unsigned alloc_specific(Call *c)
{
    uint16_t selector = (uint16_t)(r16(c, X86_EBX) | 7);
    unsigned index = selector >> 3;
    if (index == 0 || index >= 16) {
        return fail(c, PE_SELECTOR);
    }
    if (dos_dpmi_descriptor_ok(c->d, selector)) {
        return fail(c, PE_DESCRIPTOR);   /* in use */
    }
    c->d->dpmi.ldt_used[index / 8] = (uint8_t)(c->d->dpmi.ldt_used[index / 8] | 1u << (index % 8));
    dos_dpmi_set_segment(c->d, selector, 0, 0, 0x00F2);
    return ok(c);
}

/* ---- DOS memory (0100h-0102h) --------------------------------------------- */

/* Descriptors for a block of `paras` paragraphs at `segment`: one per
 * 64 KB, each with the limit of the rest of the block. */
static void dos_block_descriptors(Dos *d, uint16_t first, uint16_t segment, uint32_t paras)
{
    uint32_t size = paras * 16u, i;
    for (i = 0; i * 0x10000u < size || i == 0; i++) {
        uint32_t left = size - i * 0x10000u;
        dos_dpmi_set_segment(d, (uint16_t)(first + i * 8), ((uint32_t)segment << 4) + i * 0x10000u,
                             (left > 0x10000u ? 0x10000u : left) - (left > 0 ? 1 : 0), 0x00F2);
    }
}

static unsigned count_of(uint32_t paras)
{
    return paras == 0 ? 1 : (unsigned)((paras * 16u + 0xFFFF) / 0x10000u);
}

static unsigned dos_alloc(Call *c)
{
    uint32_t paras = r16(c, X86_EBX);
    uint16_t segment, largest, first;
    unsigned error = dos_mem_alloc(c->d, (uint16_t)paras, c->d->psp, &segment, &largest);
    if (error != 0) {
        set16(c, X86_EBX, largest);
        return fail(c, error);
    }
    first = dos_dpmi_alloc_descriptors(c->d, count_of(paras));
    if (first == 0) {
        dos_mem_free(c->d, segment);
        return fail(c, PE_DESCRIPTOR);
    }
    dos_block_descriptors(c->d, first, segment, paras);
    set16(c, X86_EAX, segment);
    set16(c, X86_EDX, first);
    return ok(c);
}

static unsigned dos_free(Call *c)
{
    uint16_t selector = (uint16_t)r16(c, X86_EDX);
    uint16_t segment;
    unsigned i, count;
    if (!dos_dpmi_descriptor_ok(c->d, selector)) {
        return fail(c, PE_SELECTOR);
    }
    segment = (uint16_t)(dos_dpmi_selector_base(c->d, selector) >> 4);
    count = count_of(dos_mem_size(c->d, segment));
    if (dos_mem_free(c->d, segment) != 0) {
        return fail(c, DE_BLOCK);
    }
    for (i = 0; i < count; i++) {
        dos_dpmi_free_descriptor(c->d, (uint16_t)(selector + i * 8));
    }
    return ok(c);
}

static unsigned dos_resize(Call *c)
{
    uint16_t selector = (uint16_t)r16(c, X86_EDX), largest;
    uint32_t paras = r16(c, X86_EBX);
    uint16_t segment;
    unsigned old_count, new_count, i, error;
    if (!dos_dpmi_descriptor_ok(c->d, selector)) {
        return fail(c, PE_SELECTOR);
    }
    segment = (uint16_t)(dos_dpmi_selector_base(c->d, selector) >> 4);
    old_count = count_of(dos_mem_size(c->d, segment));
    new_count = count_of(paras);
    for (i = old_count; i < new_count; i++) {   /* the descriptors after must be free */
        if (dos_dpmi_descriptor_ok(c->d, (uint16_t)(selector + i * 8))) {
            return fail(c, PE_DESCRIPTOR);
        }
    }
    error = dos_mem_resize(c->d, segment, (uint16_t)paras, &largest);
    if (error != 0) {
        set16(c, X86_EBX, largest);
        return fail(c, error);
    }
    for (i = new_count; i < old_count; i++) {
        dos_dpmi_free_descriptor(c->d, (uint16_t)(selector + i * 8));
    }
    for (i = old_count; i < new_count; i++) {
        unsigned index = (selector >> 3) + i;
        c->d->dpmi.ldt_used[index / 8] = (uint8_t)(c->d->dpmi.ldt_used[index / 8] |
                                                   1u << (index % 8));
    }
    dos_block_descriptors(c->d, selector, segment, paras);
    return ok(c);
}

/* ---- Interrupt vectors (0200h-0205h) --------------------------------------- */

static unsigned vector_of(const Call *c)
{
    return c->s->regs[X86_EBX] & 0xFF;
}

static unsigned get_real_vector(Call *c)
{
    uint16_t segment, offset;
    dos_dpmi_real_vector(c->d, vector_of(c), &segment, &offset);
    set16(c, X86_ECX, segment);
    set16(c, X86_EDX, offset);
    return ok(c);
}

static unsigned set_real_vector(Call *c)
{
    dos_dpmi_set_real_vector(c->d, vector_of(c), (uint16_t)r16(c, X86_ECX),
                             (uint16_t)r16(c, X86_EDX));
    return ok(c);
}

static unsigned get_exception(Call *c)
{
    unsigned v = vector_of(c);
    DosDpmi *h = &c->d->dpmi;
    if (v >= 32) {
        return fail(c, PE_VALUE);
    }
    set16(c, X86_ECX, h->exc_sel[v] != 0 ? h->exc_sel[v] : h->pm_sel[v]);
    set_offset(c, X86_EDX, h->exc_sel[v] != 0 ? h->exc_off[v] : h->pm_off[v]);
    return ok(c);
}

static unsigned set_exception(Call *c)
{
    unsigned v = vector_of(c);
    DosDpmi *h = &c->d->dpmi;
    if (v >= 32) {
        return fail(c, PE_VALUE);
    }
    h->exc_sel[v] = (uint16_t)r16(c, X86_ECX);
    h->exc_off[v] = offset_of(c, X86_EDX);
    if (h->exc_sel[v] == h->pm_sel[v] && h->exc_off[v] == h->pm_off[v]) {
        h->exc_sel[v] = 0;   /* the default given back */
    }
    return ok(c);
}

static unsigned get_vector(Call *c)
{
    unsigned v = vector_of(c);
    set16(c, X86_ECX, c->d->dpmi.pm_sel[v]);
    set_offset(c, X86_EDX, c->d->dpmi.pm_off[v]);
    return ok(c);
}

static unsigned set_vector(Call *c)
{
    unsigned v = vector_of(c);
    c->d->dpmi.pm_sel[v] = (uint16_t)r16(c, X86_ECX);
    c->d->dpmi.pm_off[v] = offset_of(c, X86_EDX);
    dos_dpmi_vector_changed(c->d, v);
    return ok(c);
}

/* ---- Real mode (0300h-0306h) -------------------------------------------------- */

static unsigned call_real(Call *c)
{
    unsigned kind = r16(c, X86_EAX);
    dos_dpmi_call_real(c->d, c->s, kind, (uint8_t)vector_of(c), es_di(c), r16(c, X86_ECX));
    return DOS_DPMI_REFLECTED;
}

static unsigned alloc_callback(Call *c)
{
    uint16_t offset = dos_dpmi_alloc_callback(c->d, c->s->seg[X86_DS].selector,
                                              offset_of(c, X86_ESI), c->s->seg[X86_ES].selector,
                                              offset_of(c, X86_EDI));
    if (offset == 0) {
        return fail(c, PE_CALLBACK);
    }
    set16(c, X86_ECX, BIOS_SEG);
    set16(c, X86_EDX, offset);
    return ok(c);
}

static unsigned free_callback(Call *c)
{
    return dos_dpmi_free_callback(c->d, (uint16_t)r16(c, X86_ECX), (uint16_t)r16(c, X86_EDX))
               ? ok(c)
               : fail(c, PE_INVALID_CALLBACK);
}

static unsigned state_save(Call *c)
{
    set16(c, X86_EAX, 0);   /* no buffer needed */
    set16(c, X86_EBX, BIOS_SEG);
    set16(c, X86_ECX, DR_DPMI_SAVE_RM);
    set16(c, X86_ESI, 0x2B);   /* the host's code at level 3 */
    set_offset(c, X86_EDI, DR_DPMI_SAVE_PM);
    return ok(c);
}

static unsigned raw_switch(Call *c)
{
    set16(c, X86_EBX, BIOS_SEG);
    set16(c, X86_ECX, DR_DPMI_RAW_RM);
    set16(c, X86_ESI, 0x2B);
    set_offset(c, X86_EDI, DR_DPMI_RAW_PM);
    return ok(c);
}

/* ---- Information (0400h) and memory (0500h-0800h) ----------------------------- */

static unsigned version(Call *c)
{
    set16(c, X86_EAX, 0x005A);
    set16(c, X86_EBX, 0x0001);   /* 32-bit clients, real mode for reflections, no paging */
    x86_set_reg8(c->s->regs, X86_CL, 3);
    set16(c, X86_EDX, 0x0870);   /* the PICs' bases */
    return ok(c);
}

static unsigned memory_info(Call *c)
{
    uint32_t at = es_di(c), largest = dos_xmem_largest_kb(c->d) * 1024u;
    uint32_t free_pages = dos_xmem_free_kb(c->d) / 4u;
    uint32_t total_pages = (c->d->xmem.end - c->d->xmem.base) / 4096u;
    unsigned i;
    for (i = 0; i < 48; i += 4) {
        dos_poke32(c->d, at + i, 0xFFFFFFFFu);
    }
    dos_poke32(c->d, at + 0x00, largest);
    dos_poke32(c->d, at + 0x04, largest / 4096u);
    dos_poke32(c->d, at + 0x08, largest / 4096u);
    dos_poke32(c->d, at + 0x0C, total_pages);
    dos_poke32(c->d, at + 0x10, free_pages);
    dos_poke32(c->d, at + 0x14, free_pages);
    dos_poke32(c->d, at + 0x18, total_pages);
    dos_poke32(c->d, at + 0x1C, free_pages);
    dos_poke32(c->d, at + 0x20, 0);
    return ok(c);
}

static uint32_t bx_cx(const Call *c)
{
    return (uint32_t)r16(c, X86_EBX) << 16 | r16(c, X86_ECX);
}

static void give_block(Call *c, unsigned handle)
{
    uint32_t at = dos_xmem_block(c->d, handle)->start;
    set16(c, X86_EBX, at >> 16);
    set16(c, X86_ECX, at & 0xFFFF);
    set16(c, X86_ESI, 0);
    set16(c, X86_EDI, handle);
}

static unsigned alloc_memory(Call *c)
{
    uint32_t bytes = bx_cx(c);
    unsigned error, handle;
    if (bytes == 0) {
        return fail(c, PE_VALUE);
    }
    handle = dos_xmem_alloc(c->d, (bytes + 1023) / 1024, &error);
    if (handle == 0) {
        return fail(c, error == XE_NO_HANDLES ? PE_HANDLE : PE_LINEAR);
    }
    dos_xmem_block(c->d, handle)->dpmi = true;
    give_block(c, handle);
    return ok(c);
}

/* The block of handle SI:DI, the client's. */
static unsigned client_block(const Call *c)
{
    unsigned handle = r16(c, X86_EDI);
    DosXblock *b = r16(c, X86_ESI) == 0 ? dos_xmem_block(c->d, handle) : NULL;
    return b != NULL && b->dpmi && handle != c->d->dpmi.host_handle ? handle : 0;
}

static unsigned free_memory(Call *c)
{
    unsigned handle = client_block(c);
    if (handle == 0) {
        return fail(c, PE_INVALID_HANDLE);
    }
    dos_xmem_free(c->d, handle);
    return ok(c);
}

static unsigned resize_memory(Call *c)
{
    unsigned handle = client_block(c);
    uint32_t bytes = bx_cx(c);
    if (handle == 0) {
        return fail(c, PE_INVALID_HANDLE);
    }
    if (bytes == 0 || dos_xmem_resize(c->d, handle, (bytes + 1023) / 1024) != XE_NONE) {
        return fail(c, bytes == 0 ? PE_VALUE : PE_LINEAR);
    }
    give_block(c, handle);
    return ok(c);
}

static unsigned page_size(Call *c)
{
    set16(c, X86_EBX, 0);
    set16(c, X86_ECX, 4096);
    return ok(c);
}

/* Linear addresses are physical: a mapping is the address itself. */
static unsigned map_physical(Call *c)
{
    return ok(c);
}

static unsigned nothing(Call *c)
{
    return ok(c);
}

/* ---- Virtual interrupts (0900h-0902h): IF itself, at IOPL 3 ------------------- */

static unsigned interrupt_state(Call *c)
{
    bool on = (c->s->eflags & X86_FLAG_IF) != 0;
    unsigned function = r16(c, X86_EAX);
    x86_set_reg8(c->s->regs, X86_AL, on ? 1 : 0);
    if (function == 0x0900) {
        c->s->eflags &= ~X86_FLAG_IF;
    } else if (function == 0x0901) {
        c->s->eflags |= X86_FLAG_IF;
    }
    return ok(c);
}

/* ---- The coprocessor (0E00h, 0E01h, DPMI 1.0's that 0.9 clients use) ----
 * With a 387 (CR0.ET) 0E00h says so; a client that emulates one asks for
 * CR0.EM, so its ESC instructions raise #NM for its handler. */
#define CR0_MP 0x2u
#define CR0_EM 0x4u

static unsigned coprocessor_status(Call *c)
{
    unsigned bits = (c->s->cr[0] & CR0_MP ? 1u : 0) | (c->s->cr[0] & CR0_EM ? 2u : 0);
    if (c->s->cr[0] & X86_CR0_ET) {
        bits |= 0x30u | 0x4u;   /* a 387, MP set for it */
    }
    set16(c, X86_EAX, bits);
    return ok(c);
}

static unsigned coprocessor_emulation(Call *c)
{
    unsigned bits = r16(c, X86_EBX);
    c->s->cr[0] = (c->s->cr[0] & ~(CR0_MP | CR0_EM)) | (bits & 1 ? CR0_MP : 0) |
                  (bits & 2 ? CR0_EM : 0);
    return ok(c);
}

static const struct {
    uint16_t function;
    Service  fn;
} SERVICES[] = {
    { 0x0000, alloc_descriptors },   { 0x0001, free_descriptor },
    { 0x0002, segment_to_descriptor }, { 0x0003, selector_increment },
    { 0x0006, get_base },            { 0x0007, set_base },
    { 0x0008, set_limit },           { 0x0009, set_rights },
    { 0x000A, create_alias },        { 0x000B, get_descriptor },
    { 0x000C, set_descriptor },      { 0x000D, alloc_specific },
    { 0x0100, dos_alloc },           { 0x0101, dos_free },
    { 0x0102, dos_resize },          { 0x0200, get_real_vector },
    { 0x0201, set_real_vector },     { 0x0202, get_exception },
    { 0x0203, set_exception },       { 0x0204, get_vector },
    { 0x0205, set_vector },          { 0x0300, call_real },
    { 0x0301, call_real },           { 0x0302, call_real },
    { 0x0303, alloc_callback },      { 0x0304, free_callback },
    { 0x0305, state_save },          { 0x0306, raw_switch },
    { 0x0400, version },             { 0x0500, memory_info },
    { 0x0501, alloc_memory },        { 0x0502, free_memory },
    { 0x0503, resize_memory },       { 0x0600, nothing },
    { 0x0601, nothing },             { 0x0602, nothing },
    { 0x0603, nothing },             { 0x0604, page_size },
    { 0x0702, nothing },             { 0x0703, nothing },
    { 0x0800, map_physical },        { 0x0801, nothing },
    { 0x0900, interrupt_state },     { 0x0901, interrupt_state },
    { 0x0902, interrupt_state },     { 0x0E00, coprocessor_status },
    { 0x0E01, coprocessor_emulation },
};

unsigned dos_dpmi_int31(Dos *d, X86State *s)
{
    unsigned function = x86_reg16(s->regs, X86_EAX);
    Call c;
    size_t i;
    c.d = d;
    c.s = s;
    c.big = d->dpmi.big;
    for (i = 0; i < CORE_ARRAY_COUNT(SERVICES); i++) {
        if (SERVICES[i].function == function) {
            return SERVICES[i].fn(&c);
        }
    }
    return fail(&c, PE_UNSUPPORTED);
}
