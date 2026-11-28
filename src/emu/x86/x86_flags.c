/*
 * emu/x86/x86_flags.c - Lazy arithmetic flags.
 *
 * An arithmetic instruction records its operation, operands and result
 * (x86_lazy_set); a flag is computed only when something reads it. INC and
 * DEC keep CF, so they write the current CF into eflags before recording.
 * Shifts by zero leave the flags untouched and record nothing.
 */
#include "emu/x86/x86_internal.h"

/* 1 when the byte has an even number of set bits. */
const uint8_t x86_parity[256] = {
#define P2(n) n, n ^ 1, n ^ 1, n
#define P4(n) P2(n), P2(n ^ 1), P2(n ^ 1), P2(n)
#define P6(n) P4(n), P4(n ^ 1), P4(n ^ 1), P4(n)
    P6(1), P6(0), P6(0), P6(1)
#undef P2
#undef P4
#undef P6
};

bool x86_flag_cf(const X86Cpu *c)
{
    const X86Lazy *l = &c->lazy;
    unsigned bits = l->size * 8u;
    switch (l->op) {
    case X86_LAZY_ADD:   return l->result < l->op1;
    case X86_LAZY_ADC:   return l->result < l->op1 || (l->carry_in && l->result == l->op1);
    case X86_LAZY_SUB:   return l->op1 < l->op2;
    case X86_LAZY_SBB:   return l->op1 < l->op2 || (l->carry_in && l->op1 == l->op2);
    case X86_LAZY_LOGIC: return false;
    case X86_LAZY_SHL:   return l->op2 <= bits && ((l->op1 >> (bits - l->op2)) & 1) != 0;
    case X86_LAZY_SHR:   return ((l->op1 >> (l->op2 - 1)) & 1) != 0;
    case X86_LAZY_SAR:
        return ((x86_sext(l->op1, l->size) >> (l->op2 > bits ? bits - 1 : l->op2 - 1)) & 1) != 0;
    default:             return (c->s.eflags & X86_FLAG_CF) != 0;   /* NONE, INC, DEC */
    }
}

bool x86_flag_of(const X86Cpu *c)
{
    const X86Lazy *l = &c->lazy;
    uint32_t sign = x86_sign(l->size);
    switch (l->op) {
    case X86_LAZY_ADD:
    case X86_LAZY_ADC:   return ((l->op1 ^ l->result) & (l->op2 ^ l->result) & sign) != 0;
    case X86_LAZY_SUB:
    case X86_LAZY_SBB:   return ((l->op1 ^ l->op2) & (l->op1 ^ l->result) & sign) != 0;
    case X86_LAZY_LOGIC: return false;
    case X86_LAZY_INC:   return l->result == sign;
    case X86_LAZY_DEC:   return l->result == sign - 1;
    case X86_LAZY_SHL:   return ((l->result & sign) != 0) != x86_flag_cf(c);
    case X86_LAZY_SHR:   return (l->op1 & sign) != 0;
    case X86_LAZY_SAR:   return false;
    default:             return (c->s.eflags & X86_FLAG_OF) != 0;
    }
}

bool x86_flag_af(const X86Cpu *c)
{
    const X86Lazy *l = &c->lazy;
    switch (l->op) {
    case X86_LAZY_ADD: case X86_LAZY_ADC: case X86_LAZY_SUB: case X86_LAZY_SBB:
    case X86_LAZY_INC: case X86_LAZY_DEC:
        return ((l->op1 ^ l->op2 ^ l->result) & 0x10) != 0;
    case X86_LAZY_NONE:
        return (c->s.eflags & X86_FLAG_AF) != 0;
    default:
        return false;
    }
}

void x86_flags_sync(X86Cpu *c)
{
    uint32_t f;
    if (c->lazy.op == X86_LAZY_NONE) {
        return;
    }
    f = c->s.eflags & ~X86_ARITH_FLAGS;
    f |= x86_flag_cf(c) ? X86_FLAG_CF : 0;
    f |= x86_flag_pf(c) ? X86_FLAG_PF : 0;
    f |= x86_flag_af(c) ? X86_FLAG_AF : 0;
    f |= x86_flag_zf(c) ? X86_FLAG_ZF : 0;
    f |= x86_flag_sf(c) ? X86_FLAG_SF : 0;
    f |= x86_flag_of(c) ? X86_FLAG_OF : 0;
    c->s.eflags = f;
    c->lazy.op = X86_LAZY_NONE;
}

uint32_t x86_flags_get(X86Cpu *c)
{
    x86_flags_sync(c);
    return c->s.eflags;
}

void x86_flags_set(X86Cpu *c, uint32_t value, uint32_t mask)
{
    uint32_t old = c->s.eflags;
    x86_flags_sync(c);
    c->s.eflags = (c->s.eflags & ~mask) | (value & mask);
    /* Bit 1 is always set; bits 3, 5 and 15 always clear. */
    c->s.eflags = (c->s.eflags | 0x2u) & ~0x8028u;
    if ((old ^ c->s.eflags) & X86_FLAG_AC) {
        x86_tlb_select(c);   /* alignment checks at level 3 (486) */
    }
}

bool x86_condition_slow(const X86Cpu *c, unsigned cc)
{
    bool r;
    switch (cc >> 1) {
    case 0:  r = x86_flag_of(c); break;
    case 1:  r = x86_flag_cf(c); break;
    case 2:  r = x86_flag_zf(c); break;
    case 3:  r = x86_flag_cf(c) || x86_flag_zf(c); break;
    case 4:  r = x86_flag_sf(c); break;
    case 5:  r = x86_flag_pf(c); break;
    case 6:  r = x86_flag_sf(c) != x86_flag_of(c); break;
    default: r = x86_flag_zf(c) || x86_flag_sf(c) != x86_flag_of(c); break;
    }
    return r != ((cc & 1) != 0);
}
