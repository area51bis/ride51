/*
 * emu/dos/dos_vcpi.c - VCPI 1.0 (07 §7, §8), the EMM386 equivalent's
 * interface for DOS extenders that bring their own protected-mode
 * environment (INT 67h AH = DEh).
 *
 * From V86 mode: DE00h presence (1.0), DE01h the protected-mode
 * interface (the client's first page table filled with the monitor's
 * mapping of the first megabyte and the HMA, three descriptors for the
 * client's GDT: the server's 32-bit code at F0000h, flat data twice, and
 * the entry point's offset), DE02h the last page that could be had, DE03h
 * free pages, DE04h and DE05h a 4 KB page of the EMM's pool taken and
 * given back, DE06h the physical page behind a page of the first
 * megabyte, DE07h CR0, DE08h and DE09h the debug registers, DE0Ah and
 * DE0Bh the PICs' vector bases as the client reports them, DE0Ch the
 * switch to the client's protected mode (its CR3, GDT, IDT, LDT and TSS,
 * the TSS's busy bit set as LTR does, at CS:EIP at level 0 with
 * interrupts off; EAX, ESI and DS-GS destroyed, SS left for the client
 * to load). From protected mode, through a 32-bit far call to the entry:
 * DE03h-DE05h, and DE0Ch back to V86 mode with the segments and stack the
 * client left on its stack.
 */
#include "emu/dos/dos_internal.h"

#include <string.h>

/* Status codes (AH). */
enum { VE_OK = 0x00, VE_FUNCTION = 0x8F, VE_NO_PAGE = 0x88, VE_PAGE = 0x8A, VE_FIRST_MB = 0x8B };

/* The client's page table gets the first megabyte and the HMA. */
#define PT_ENTRIES 0x110u
#define PTE_KEEP   0xFFFFF1FFu   /* bits 9-11 are the client's */

static void set_ah(X86State *s, unsigned status)
{
    x86_set_reg8(s->regs, X86_AH, status);
}

/* The functions both modes have: DE03h-DE05h. */
static bool common(Dos *d, X86State *s)
{
    uint32_t physical;
    switch (x86_reg8(s->regs, X86_AL)) {
    case 0x03:
        s->regs[X86_EDX] = dos_emm_pages_free(d);
        set_ah(s, VE_OK);
        return true;
    case 0x04:
        if (!dos_emm_page_alloc(d, &physical)) {
            set_ah(s, VE_NO_PAGE);
            return true;
        }
        s->regs[X86_EDX] = physical;
        set_ah(s, VE_OK);
        return true;
    case 0x05:
        physical = s->regs[X86_EDX] & ~(X86_PAGE_SIZE - 1);
        if (!dos_emm_page_owned(d, physical)) {
            set_ah(s, VE_PAGE);
            return true;
        }
        dos_emm_page_free(d, physical);
        set_ah(s, VE_OK);
        return true;
    default:
        return false;
    }
}

static void put_desc(Dos *d, uint32_t at, uint32_t base, uint32_t limit, unsigned attr)
{
    if (limit > 0xFFFFFu) {
        attr |= 0x8000u;
        limit >>= 12;
    }
    dos_poke32(d, at, (limit & 0xFFFFu) | base << 16);
    dos_poke32(d, at + 4, ((base >> 16) & 0xFFu) | (attr & 0xFFu) << 8 | (limit & 0xF0000u) |
                              (attr & 0xF000u) << 8 | (base & 0xFF000000u));
}

static void interface(Dos *d, X86State *s)
{
    uint32_t table = dos_linear(s->seg[X86_ES].selector, x86_reg16(s->regs, X86_EDI));
    uint32_t descs = dos_linear(s->seg[X86_DS].selector, x86_reg16(s->regs, X86_ESI));
    uint32_t page;
    for (page = 0; page < PT_ENTRIES; page++) {
        dos_poke32(d, table + page * 4u, (dos_emm_mapped(d, page) | 0x007u) & PTE_KEEP);
    }
    x86_set_reg16(s->regs, X86_EDI, x86_reg16(s->regs, X86_EDI) + PT_ENTRIES * 4u);
    put_desc(d, descs, PC_ROM_BASE, 0xFFFF, 0x409A);         /* 32-bit code, level 0 */
    put_desc(d, descs + 8, 0, 0xFFFFFFFFu, 0x4092);          /* flat data */
    put_desc(d, descs + 16, 0, 0xFFFFFFFFu, 0x4092);
    s->regs[X86_EBX] = DR_VCPI_PM;
    set_ah(s, VE_OK);
}

/* A descriptor of the client's GDT (through its page tables, now in CR3). */
static void read_desc(Dos *d, const X86State *s, uint16_t selector, X86Segment *out)
{
    uint32_t at = s->gdtr.base + (selector & ~7u);
    uint32_t lo = dos_peek32(d, at), hi = dos_peek32(d, at + 4);
    uint32_t limit = (lo & 0xFFFFu) | (hi & 0xF0000u);
    out->selector = selector;
    out->base = (lo >> 16) | (hi & 0xFFu) << 16 | (hi & 0xFF000000u);
    out->limit = (hi & 0x800000u) ? limit << 12 | 0xFFFu : limit;
    out->attr = (uint16_t)(((hi >> 8) & 0xFFu) | ((hi >> 12) & 0xF000u));
}

/* DE0Ch from V86 mode: the client's tables, then its code at level 0. */
static void to_protected(Dos *d, X86State *s)
{
    uint32_t at = s->regs[X86_ESI];
    uint32_t gdt = dos_peek32(d, at + 4), idt = dos_peek32(d, at + 8);
    uint16_t ldt = dos_peek16(d, at + 12), tr = dos_peek16(d, at + 14);
    uint32_t eip = dos_peek32(d, at + 16);
    uint16_t cs = dos_peek16(d, at + 20);
    unsigned i;
    s->cr[3] = dos_peek32(d, at);
    s->gdtr.limit = dos_peek16(d, gdt);
    s->gdtr.base = dos_peek32(d, gdt + 2);
    s->idtr.limit = dos_peek16(d, idt);
    s->idtr.base = dos_peek32(d, idt + 2);
    s->cr[0] |= X86_CR0_PE | X86_CR0_PG;
    s->eflags &= ~(X86_FLAG_VM | X86_FLAG_IF | X86_FLAG_TF | X86_FLAG_NT);
    x86_cpu_flush_tlb(d->cpu);
    if (ldt & ~3u) {
        read_desc(d, s, ldt, &s->ldtr);
    } else {
        memset(&s->ldtr, 0, sizeof(s->ldtr));
    }
    read_desc(d, s, tr, &s->task);
    s->task.attr |= 0x0002u;   /* busy, as LTR leaves it */
    dos_poke8(d, s->gdtr.base + (tr & ~7u) + 5, dos_peek8(d, s->gdtr.base + (tr & ~7u) + 5) | 2);
    s->seg[X86_CS].selector = cs;
    s->eip = eip;
    s->regs[X86_EAX] = 0;
    s->regs[X86_ESI] = 0;
    x86_cpu_sync(d->cpu);
    x86_cpu_load_segment(d->cpu, X86_CS, cs);
    for (i = 0; i < X86_SEG_COUNT; i++) {
        if (i != X86_CS && i != X86_SS) {
            x86_cpu_load_segment(d->cpu, i, 0);
        }
    }
    x86_cpu_sync(d->cpu);
}

void dos_vcpi_call(Dos *d, X86State *s)
{
    DosEmm *e = &d->emm;
    unsigned i;
    if (common(d, s)) {
        return;
    }
    switch (x86_reg8(s->regs, X86_AL)) {
    case 0x00:
        x86_set_reg16(s->regs, X86_EBX, 0x0100);   /* 1.0 */
        break;
    case 0x01:
        interface(d, s);
        return;
    case 0x02:
        s->regs[X86_EDX] = (d->m->ram_size - 1) & ~(X86_PAGE_SIZE - 1);
        break;
    case 0x06:
        if (x86_reg16(s->regs, X86_ECX) >= 0x100) {
            set_ah(s, VE_FIRST_MB);
            return;
        }
        s->regs[X86_EDX] = dos_emm_mapped(d, x86_reg16(s->regs, X86_ECX));
        break;
    case 0x07:
        s->regs[X86_EBX] = s->cr[0];
        break;
    case 0x08:
    case 0x09: {
        uint32_t at = dos_linear(s->seg[X86_ES].selector, x86_reg16(s->regs, X86_EDI));
        for (i = 0; i < 8; i++) {
            if (x86_reg8(s->regs, X86_AL) == 0x08) {
                dos_poke32(d, at + i * 4u, s->dr[i]);
            } else if (i != 4 && i != 5) {
                s->dr[i] = dos_peek32(d, at + i * 4u);
            }
        }
        break;
    }
    case 0x0A:
        x86_set_reg16(s->regs, X86_EBX, e->vcpi_master);
        x86_set_reg16(s->regs, X86_ECX, e->vcpi_slave);
        break;
    case 0x0B:
        e->vcpi_master = (uint16_t)x86_reg16(s->regs, X86_EBX);
        e->vcpi_slave = (uint16_t)x86_reg16(s->regs, X86_ECX);
        break;
    case 0x0C:
        to_protected(d, s);
        return;
    default:
        set_ah(s, VE_FUNCTION);
        return;
    }
    set_ah(s, VE_OK);
}

/* The 32-bit far call to the entry: DE0Ch goes back to V86 mode with what
 * the client left on its stack (past the return address); the others
 * return through the stub's RETF. */
X86TrapResult dos_vcpi_pm(Dos *d)
{
    X86State *s = x86_cpu_state(d->cpu);
    uint16_t segs[X86_SEG_COUNT];
    uint32_t at, regs[8];
    if (!d->emm.active) {
        return X86_TRAP_STOP;
    }
    if (x86_reg16(s->regs, X86_EAX) != 0xDE0C) {
        if (x86_reg8(s->regs, X86_AH) != 0xDE || !common(d, s)) {
            set_ah(s, VE_FUNCTION);
        }
        return X86_TRAP_CONTINUE;
    }
    at = s->seg[X86_SS].base +
         (s->regs[X86_ESP] & ((s->seg[X86_SS].attr & X86_SEG_ATTR_BIG) ? 0xFFFFFFFFu : 0xFFFFu));
    memcpy(regs, s->regs, sizeof(regs));
    regs[X86_EAX] = 0;
    regs[X86_ESP] = dos_peek32(d, at + 0x14);
    segs[X86_CS] = dos_peek16(d, at + 0x0C);
    segs[X86_SS] = dos_peek16(d, at + 0x18);
    segs[X86_ES] = dos_peek16(d, at + 0x1C);
    segs[X86_DS] = dos_peek16(d, at + 0x20);
    segs[X86_FS] = dos_peek16(d, at + 0x24);
    segs[X86_GS] = dos_peek16(d, at + 0x28);
    dos_emm_enter_real(d, segs, dos_peek32(d, at + 0x08), regs,
                       s->eflags & ~(X86_FLAG_IF | X86_FLAG_TF));
    return X86_TRAP_CONTINUE;
}
