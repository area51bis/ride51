/*
 * emu/x86/x86_paging.c - Linear memory: the TLB, paging and the slow paths
 * of linear accesses (07 §2).
 *
 * Every linear access looks up the TLB of the current privilege (the hot
 * path, inline in x86_internal.h). A miss fills the entry: without paging
 * the page maps to itself (A20 applied); with paging the page directory
 * and table are read, their accessed bits (and the table's dirty bit on a
 * write) set, and the access checked as the 386 does (user pages for level
 * 3 accesses, writable ones for its writes; level 0-2 may write any page
 * unless CR0.WP, a 486's, says otherwise), else a page fault with CR2 and
 * its error code. Level 3 with alignment checks (486: CR0.AM, EFLAGS.AC)
 * has its own TLB without fast tags: its slow path raises #AC.
 *
 * Fast tags send an access straight to host memory; they exist only for
 * pages the memory map points at (RAM and ROM, not devices), and the
 * write tag only while the page holds no decoded code. When the map
 * takes a page's write pointer away (decoded code, a remapping) the entries
 * that could write it lose their fast write tag: each physical page knows
 * which entry writes it (write_slot), or that several may (then the TLB is
 * searched). Pointers the map adds are picked up by the slow path, which
 * refreshes the fast tags of the entry it used.
 */
#include "emu/x86/x86_internal.h"

#include "core/alloc.h"

#include <string.h>

/* Page directory and table entries. */
#define PTE_PRESENT  0x001u
#define PTE_WRITABLE 0x002u
#define PTE_USER     0x004u
#define PTE_ACCESSED 0x020u
#define PTE_DIRTY    0x040u
#define PTE_FRAME    0xFFFFF000u

/* Page fault error code. */
#define PF_PROTECTION 0x1u
#define PF_WRITE      0x2u
#define PF_USER       0x4u

/* Which TLB is the current one. */
static unsigned tlb_current(const X86Cpu *c)
{
    unsigned which;
    for (which = 0; which < X86_TLB_COUNT - 1; which++) {
        if (c->tlb == c->tlbs[which]) {
            break;
        }
    }
    return which;
}

static size_t tlb_index(const X86Cpu *c, const X86TlbEntry *e, unsigned which)
{
    return (size_t)(e - c->tlbs[which]);
}

/* ---- Physical memory of the page tables -------------------------------- */

static uint32_t phys_read32(const X86Cpu *c, uint32_t phys)
{
    uint32_t v = 0;
    unsigned i;
    for (i = 0; i < 4; i++) {
        v |= (uint32_t)x86_memmap_read8(c->mem, phys + i) << (i * 8);
    }
    return v;
}

static void phys_write32(const X86Cpu *c, uint32_t phys, uint32_t v)
{
    unsigned i;
    for (i = 0; i < 4; i++) {
        x86_memmap_write8(c->mem, phys + i, (uint8_t)(v >> (i * 8)));
    }
}

/* ---- Filling entries ------------------------------------------------------- */

/* Sets the fast tags of `e` (in TLB `which`) from the memory map. */
static void set_fast(X86Cpu *c, X86TlbEntry *e, unsigned which)
{
    uint32_t page = e->phys >> X86_PAGE_SHIFT;
    uint8_t *r = page < c->page_count ? c->read_pages[page] : NULL;
    uint8_t *w = page < c->page_count ? c->write_pages[page] : NULL;
    if (which == X86_TLB_ALIGNED) {   /* every access is checked on the slow path */
        r = NULL;
        w = NULL;
    }
    e->read_fast = r != NULL ? e->read_tag : X86_TLB_NONE;
    e->addend = r != NULL ? (uintptr_t)r - e->read_tag : 0;
    if (w != NULL && w == r && e->write_tag != X86_TLB_NONE) {
        uint16_t *slot = &c->write_slot[which][page];
        uint16_t me = (uint16_t)(tlb_index(c, e, which) + 1);
        if (*slot != 0 && *slot != me && *slot != X86_TLB_ALIASED) {
            const X86TlbEntry *other = &c->tlbs[which][*slot - 1];
            if (other->write_fast != X86_TLB_NONE && other->phys == e->phys) {
                me = X86_TLB_ALIASED;   /* two linear pages write this one */
            }
        }
        if (*slot != X86_TLB_ALIASED) {
            *slot = me;
        }
        e->write_fast = e->write_tag;
    } else {
        e->write_fast = X86_TLB_NONE;
    }
}

static CORE_NORETURN void page_fault(X86Cpu *c, uint32_t linear, uint32_t error)
{
    c->s.cr[2] = linear;
    x86_fault_code(c, X86_EXC_PF, error);
}

/* Reads the page directory and table entries of `linear`; false if one is
 * not present. */
static bool walk(const X86Cpu *c, uint32_t linear, uint32_t *pde_at, uint32_t *pde,
                 uint32_t *pte_at, uint32_t *pte)
{
    *pde_at = ((c->s.cr[3] & PTE_FRAME) | ((linear >> 22) << 2)) & c->a20_mask;
    *pde = phys_read32(c, *pde_at);
    if (!(*pde & PTE_PRESENT)) {
        return false;
    }
    *pte_at = ((*pde & PTE_FRAME) | (((linear >> 12) & 0x3FFu) << 2)) & c->a20_mask;
    *pte = phys_read32(c, *pte_at);
    return (*pte & PTE_PRESENT) != 0;
}

/* Fills `e` for `linear` with an access of `kind` by `user` code. */
static void fill(X86Cpu *c, X86TlbEntry *e, unsigned which, uint32_t linear, unsigned kind)
{
    uint32_t page = linear & ~X86_PAGE_MASK;
    bool user = which != X86_TLB_SUPERVISOR;
    bool write = kind == X86_ACCESS_WRITE;
    bool wp = (c->s.cr[0] & X86_CR0_WP) != 0;   /* 486: levels 0-2 obey read-only pages */
    if (!c->paging) {
        e->phys = page & c->a20_mask;
        e->read_tag = page;
        e->write_tag = page;
    } else {
        uint32_t pde_at, pde, pte_at, pte, rights, error;
        error = (write ? PF_WRITE : 0) | (user ? PF_USER : 0);
        if (!walk(c, linear, &pde_at, &pde, &pte_at, &pte)) {
            page_fault(c, linear, error);
        }
        rights = pde & pte;
        if ((user && !(rights & PTE_USER)) ||
            ((user || wp) && write && !(rights & PTE_WRITABLE))) {
            page_fault(c, linear, error | PF_PROTECTION);
        }
        if (!(pde & PTE_ACCESSED)) {
            phys_write32(c, pde_at, pde | PTE_ACCESSED);
        }
        if ((pte | PTE_ACCESSED | (write ? PTE_DIRTY : 0)) != pte) {
            pte |= PTE_ACCESSED | (write ? PTE_DIRTY : 0);
            phys_write32(c, pte_at, pte);
        }
        e->phys = (pte & PTE_FRAME) & c->a20_mask;
        e->read_tag = page;
        e->write_tag = (pte & PTE_DIRTY) && ((!user && !wp) || (rights & PTE_WRITABLE))
                           ? page
                           : X86_TLB_NONE;
    }
    set_fast(c, e, which);
}

uint32_t x86_translate(X86Cpu *c, uint32_t linear, unsigned kind)
{
    unsigned which = tlb_current(c);
    X86TlbEntry *e = x86_tlb_entry(c->tlb, linear);
    uint32_t page = linear & ~X86_PAGE_MASK;
    uint32_t tag = kind == X86_ACCESS_WRITE ? e->write_tag : e->read_tag;
    if (tag != page) {
        fill(c, e, which, linear, kind);
    } else if (kind == X86_ACCESS_WRITE && e->write_fast != page &&
               (e->phys >> X86_PAGE_SHIFT) < c->page_count &&
               c->write_pages[e->phys >> X86_PAGE_SHIFT] != NULL) {
        set_fast(c, e, which);   /* its decoded code is gone: writable again */
    }
    return e->phys | (linear & X86_PAGE_MASK);
}

uint32_t x86_code_phys_miss(X86Cpu *c, uint32_t linear)
{
    c->start_eip = c->s.eip;
    c->start_esp = c->s.regs[X86_ESP];
    return x86_translate(c, linear, X86_ACCESS_READ);
}

bool x86_probe(const X86Cpu *c, uint32_t linear, uint32_t *phys)
{
    uint32_t pde_at, pde, pte_at, pte;
    if (!c->paging) {
        *phys = linear & c->a20_mask;
        return true;
    }
    if (!walk(c, linear, &pde_at, &pde, &pte_at, &pte)) {
        return false;
    }
    *phys = ((pte & PTE_FRAME) | (linear & X86_PAGE_MASK)) & c->a20_mask;
    return true;
}

/* ---- Flushes --------------------------------------------------------------- */

static void clear(X86TlbEntry *e)
{
    e->read_fast = X86_TLB_NONE;
    e->write_fast = X86_TLB_NONE;
    e->read_tag = X86_TLB_NONE;
    e->write_tag = X86_TLB_NONE;
}

void x86_tlb_flush(X86Cpu *c)
{
    unsigned which;
    size_t i;
    for (which = 0; which < X86_TLB_COUNT; which++) {
        for (i = 0; i < X86_TLB_SIZE; i++) {
            clear(&c->tlbs[which][i]);
        }
        memset(c->write_slot[which], 0, c->page_count * sizeof(uint16_t));
    }
    c->chain_key += 4;   /* a new generation (the low bits: the TLB) */
    c->resume = NULL;   /* the running block may now be elsewhere */
}

/* Takes the fast write tag from every entry that may write `page`. */
static void drop_writers(X86Cpu *c, uint32_t page)
{
    unsigned which;
    for (which = 0; which < X86_TLB_COUNT; which++) {
        uint16_t slot = c->write_slot[which][page];
        X86TlbEntry *tlb = c->tlbs[which];
        if (slot == X86_TLB_ALIASED) {
            size_t i;
            for (i = 0; i < X86_TLB_SIZE; i++) {
                if (tlb[i].phys >> X86_PAGE_SHIFT == page) {
                    tlb[i].write_fast = X86_TLB_NONE;
                }
            }
        } else if (slot != 0 && tlb[slot - 1].phys >> X86_PAGE_SHIFT == page) {
            tlb[slot - 1].write_fast = X86_TLB_NONE;
        }
        c->write_slot[which][page] = 0;
    }
}

void x86_tlb_protected(X86Cpu *c, uint32_t page)
{
    if (page < c->page_count) {
        drop_writers(c, page);
    }
}

void x86_cpu_invalidate_page(X86Cpu *c, uint32_t linear)
{
    uint32_t page = linear & ~X86_PAGE_MASK;
    unsigned which;
    for (which = 0; which < X86_TLB_COUNT; which++) {
        X86TlbEntry *e = x86_tlb_entry(c->tlbs[which], linear);
        if (e->read_tag == page || e->write_tag == page) {
            clear(e);
        }
    }
    c->chain_key += 4;   /* blocks chained through the old translation */
    c->resume = NULL;
}

void x86_cpu_flush_tlb(X86Cpu *c)
{
    x86_tlb_flush(c);
}

bool x86_cpu_physical(const X86Cpu *c, uint32_t linear, uint32_t *physical)
{
    return x86_probe(c, linear, physical);
}

/* ---- Slow paths ------------------------------------------------------------- */

/* A misaligned access at level 3 with alignment checks (486): #AC. */
static void check_alignment(X86Cpu *c, uint32_t linear, unsigned size)
{
    if (c->tlb == c->tlbs[X86_TLB_ALIGNED] && (linear & (size - 1)) != 0) {
        x86_fault_code(c, X86_EXC_AC, 0);
    }
}

uint32_t x86_linear_read_slow(X86Cpu *c, uint32_t linear, unsigned size)
{
    uint32_t phys, in_page = X86_PAGE_SIZE - (linear & X86_PAGE_MASK);
    uint32_t v = 0;
    unsigned i;
    check_alignment(c, linear, size);
    phys = x86_translate(c, linear, X86_ACCESS_READ);
    for (i = 0; i < size; i++) {
        if (i == in_page) {
            phys = x86_translate(c, linear + i, X86_ACCESS_READ) - i;
        }
        v |= (uint32_t)x86_memmap_read8(c->mem, phys + i) << (i * 8);
    }
    return v;
}

void x86_linear_write_slow(X86Cpu *c, uint32_t linear, unsigned size, uint32_t v)
{
    uint32_t next = c->s.seg[X86_CS].base + c->s.eip;
    uint32_t in_page = X86_PAGE_SIZE - (linear & X86_PAGE_MASK);
    uint32_t phys[2];
    unsigned i;
    check_alignment(c, linear, size);
    phys[0] = x86_translate(c, linear, X86_ACCESS_WRITE);
    phys[1] = size > in_page ? x86_translate(c, linear + in_page, X86_ACCESS_WRITE) - in_page
                             : phys[0];
    if (c->running && (linear - next < c->queue_size || next - linear < size)) {
        x86_queue_capture(c);   /* into the bytes ahead of the instruction */
    }
    for (i = 0; i < size; i++) {
        x86_memmap_write8(c->mem, phys[i >= in_page] + i, (uint8_t)(v >> (i * 8)));
    }
}

uint32_t x86_system_read(X86Cpu *c, uint32_t linear, unsigned size)
{
    X86TlbEntry *tlb = c->tlb;
    uint32_t v;
    c->tlb = c->tlbs[X86_TLB_SUPERVISOR];   /* a fault selects the TLB again */
    v = x86_linear_read(c, linear, size);
    c->tlb = tlb;
    return v;
}

void x86_system_write(X86Cpu *c, uint32_t linear, unsigned size, uint32_t v)
{
    X86TlbEntry *tlb = c->tlb;
    c->tlb = c->tlbs[X86_TLB_SUPERVISOR];
    x86_linear_write(c, linear, size, v);
    c->tlb = tlb;
}

/* ---- Control registers ------------------------------------------------------ */

void x86_write_cr3(X86Cpu *c, uint32_t value)
{
    c->s.cr[3] = value;
    x86_tlb_flush(c);
}

/* ---- Lifetime and the public peeks ------------------------------------------- */

void x86_paging_init(X86Cpu *c)
{
    unsigned which;
    for (which = 0; which < X86_TLB_COUNT; which++) {
        c->tlbs[which] = CORE_NEW_ARRAY(X86TlbEntry, X86_TLB_SIZE);
        c->write_slot[which] = CORE_NEW_ARRAY(uint16_t, c->page_count > 0 ? c->page_count : 1);
    }
    c->tlb = c->tlbs[X86_TLB_SUPERVISOR];
    x86_tlb_flush(c);
}

void x86_paging_fini(X86Cpu *c)
{
    unsigned which;
    for (which = 0; which < X86_TLB_COUNT; which++) {
        core_free(c->tlbs[which]);
        core_free(c->write_slot[which]);
    }
}

/* Debuggers and services written in C: through the page tables without
 * faulting or changing them; an absent page reads as an empty bus and
 * ignores writes. */
static uint8_t peek_byte(const X86Cpu *c, uint32_t linear)
{
    uint32_t phys;
    return x86_probe(c, linear, &phys) ? x86_memmap_read8(c->mem, phys) : 0xFF;
}

static uint32_t peek(const X86Cpu *c, uint32_t linear, unsigned size)
{
    uint32_t v = 0, phys;
    unsigned i;
    if ((linear & X86_PAGE_MASK) + size <= X86_PAGE_SIZE) {   /* one page: one walk */
        if (!x86_probe(c, linear, &phys)) {
            return 0xFFFFFFFFu >> (32 - size * 8);
        }
        for (i = 0; i < size; i++) {
            v |= (uint32_t)x86_memmap_read8(c->mem, phys + i) << (i * 8);
        }
        return v;
    }
    for (i = 0; i < size; i++) {
        v |= (uint32_t)peek_byte(c, linear + i) << (i * 8);
    }
    return v;
}

static void poke(X86Cpu *c, uint32_t linear, unsigned size, uint32_t v)
{
    uint32_t phys;
    unsigned i;
    bool one_page = (linear & X86_PAGE_MASK) + size <= X86_PAGE_SIZE;
    if (one_page && !x86_probe(c, linear, &phys)) {
        return;
    }
    for (i = 0; i < size; i++) {
        if (one_page) {
            x86_memmap_write8(c->mem, phys + i, (uint8_t)(v >> (i * 8)));
        } else if (x86_probe(c, linear + i, &phys)) {
            x86_memmap_write8(c->mem, phys, (uint8_t)(v >> (i * 8)));
        }
    }
}

uint8_t x86_cpu_peek8(const X86Cpu *c, uint32_t linear)
{
    return (uint8_t)peek(c, linear, 1);
}

uint16_t x86_cpu_peek16(const X86Cpu *c, uint32_t linear)
{
    return (uint16_t)peek(c, linear, 2);
}

uint32_t x86_cpu_peek32(const X86Cpu *c, uint32_t linear)
{
    return peek(c, linear, 4);
}

void x86_cpu_poke8(X86Cpu *c, uint32_t linear, uint8_t value)
{
    poke(c, linear, 1, value);
}

void x86_cpu_poke16(X86Cpu *c, uint32_t linear, uint16_t value)
{
    poke(c, linear, 2, value);
}

void x86_cpu_poke32(X86Cpu *c, uint32_t linear, uint32_t value)
{
    poke(c, linear, 4, value);
}
