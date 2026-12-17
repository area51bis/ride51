/*
 * emu/arm/arm.c - An ARM60 (ARMv3) in ARM mode (see arm.h).
 */
#include "emu/arm/arm.h"

#include "core/bytes.h"

#include <string.h>

#define BIT(op, n) (((op) >> (n)) & 1u)
#define REG(op, n) (((op) >> (n)) & 15u)

/* The conditions passing for each NZCV (bit n: condition n, EQ to NV). */
static const uint16_t CONDITIONS[16] = {
    0x56AAu, 0x6A6Au, 0x55A6u, 0x6966u, 0x66A9u, 0x6A69u, 0x66A5u, 0x6A65u,
    0x6A9Au, 0x565Au, 0x6996u, 0x5556u, 0x6A99u, 0x6659u, 0x6A95u, 0x6655u,
};

/* Each mode's bank (by CPSR's low 5 bits; ARM_BANK_NONE for the invalid ones). */
static const uint8_t BANK_OF[32] = {
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
    ARM_BANK_USR, ARM_BANK_FIQ, ARM_BANK_IRQ, ARM_BANK_SVC, 6, 6, 6, ARM_BANK_ABT,
    6, 6, 6, ARM_BANK_UND, 6, 6, 6, ARM_BANK_USR,
};

/* ---- Modes and status ----------------------------------------------------------------- */

static void set_mode(Arm *a, unsigned mode)
{
    unsigned from = BANK_OF[a->mode], to = BANK_OF[mode];
    a->mode = mode;
    if (from == to) {
        return;
    }
    if (from == ARM_BANK_FIQ) {
        memcpy(a->bank[ARM_BANK_FIQ], &a->r[8], 7u * sizeof a->r[0]);
    } else {
        memcpy(a->bank[ARM_BANK_USR], &a->r[8], 5u * sizeof a->r[0]);
        a->bank[from][5] = a->r[13];
        a->bank[from][6] = a->r[14];
    }
    if (to == ARM_BANK_NONE) {   /* no R13, R14: zeros, written to nowhere */
        a->bank[to][5] = a->bank[to][6] = 0;
    }
    if (to == ARM_BANK_FIQ) {
        memcpy(&a->r[8], a->bank[ARM_BANK_FIQ], 7u * sizeof a->r[0]);
    } else {
        memcpy(&a->r[8], a->bank[ARM_BANK_USR], 5u * sizeof a->r[0]);
        a->r[13] = a->bank[to][5];
        a->r[14] = a->bank[to][6];
    }
}

uint32_t arm_cpsr(const Arm *a)
{
    return (uint32_t)a->n << 31 | (uint32_t)a->z << 30 | (uint32_t)a->c << 29 |
           (uint32_t)a->v << 28 | (uint32_t)a->i << 7 | (uint32_t)a->f << 6 | a->mode;
}

/* Bit 0 of `fields`: the control byte (the mode, I, F); bit 3: the flags. */
static void set_cpsr(Arm *a, unsigned fields, uint32_t value)
{
    if (fields & 1u) {
        a->i = BIT(value, 7) != 0;
        a->f = BIT(value, 6) != 0;
        set_mode(a, (value & 0x1Fu) | 0x10u);
    }
    if (fields & 8u) {
        a->n = BIT(value, 31) != 0;
        a->z = BIT(value, 30) != 0;
        a->c = BIT(value, 29) != 0;
        a->v = BIT(value, 28) != 0;
    }
}

/* Whether the mode has an SPSR (not USR, SYS: their bank's, kept unwritten). */
static bool has_spsr(const Arm *a)
{
    return BANK_OF[a->mode] != ARM_BANK_USR;
}

static void set_spsr(Arm *a, unsigned fields, uint32_t value)
{
    uint32_t *psr = &a->spsr[BANK_OF[a->mode]];
    if (BANK_OF[a->mode] == ARM_BANK_USR || BANK_OF[a->mode] == ARM_BANK_NONE) {
        return;
    }
    if (fields & 1u) {
        *psr = (*psr & ~0xFFu) | (value & 0xDFu) | 0x10u;
    }
    if (fields & 8u) {
        *psr = (*psr & 0x0FFFFFFFu) | (value & 0xF0000000u);
    }
}

/* ---- The bus ----------------------------------------------------------------------------- */

static uint32_t read_word(Arm *a, uint32_t address)
{
    const ArmRegion *g = &a->region[address >> 29];
    a->t++;
    if (g->data != NULL) {
        return core_get_le32(g->data + (address & g->mask & ~3u));
    }
    return a->bus.read(a->bus.user, address & ~3u, 4);
}

static uint32_t read_byte(Arm *a, uint32_t address)
{
    const ArmRegion *g = &a->region[address >> 29];
    a->t++;
    if (g->data != NULL) {
        return g->data[address & g->mask];
    }
    return a->bus.read(a->bus.user, address, 1) & 0xFFu;
}

static void write_word(Arm *a, uint32_t address, uint32_t value)
{
    const ArmRegion *g = &a->region[address >> 29];
    a->t++;
    if (g->data == NULL) {
        a->bus.write(a->bus.user, address & ~3u, value, 4);
    } else if (g->writable) {
        core_put_le32(g->data + (address & g->mask & ~3u), value);
    }
}

static void write_byte(Arm *a, uint32_t address, uint32_t value)
{
    const ArmRegion *g = &a->region[address >> 29];
    a->t++;
    if (g->data == NULL) {
        a->bus.write(a->bus.user, address, value & 0xFFu, 1);
    } else if (g->writable) {
        g->data[address & g->mask] = (uint8_t)value;
    }
}

static uint32_t ror(uint32_t value, unsigned n)
{
    n &= 31u;
    return n == 0 ? value : (value >> n | value << (32u - n));
}

/* LDR's word: the aligned word rotated by the address's low bits. */
static uint32_t load_word(Arm *a, uint32_t address)
{
    return ror(read_word(a, address), (address & 3u) * 8u);
}

uint32_t arm_peek(const Arm *a, uint32_t address)
{
    const ArmRegion *g = &a->region[address >> 29];
    return g->data != NULL ? core_get_le32(g->data + (address & g->mask & ~3u)) : 0;
}

/* ---- Registers ---------------------------------------------------------------------------- */

static void set_pc(Arm *a, uint32_t address)
{
    a->r[15] = address & ~3u;
    a->reload = true;
}

static void set_reg(Arm *a, unsigned n, uint32_t value)
{
    if (n == 15u) {
        set_pc(a, value);
    } else {
        a->r[n] = value;
    }
}

static void exception(Arm *a, unsigned mode, uint32_t vector)
{
    uint32_t psr = arm_cpsr(a);
    uint32_t back = a->r[15] - 4u;   /* the next instruction's */
    set_mode(a, mode);
    a->spsr[BANK_OF[mode]] = psr;
    if (mode == ARM_FIQ) {
        a->f = true;
    }
    a->i = true;
    a->r[14] = back;
    set_pc(a, vector);
}

static void undefined(Arm *a)
{
    exception(a, ARM_UND, 0x04u);
}

/* ---- The barrel shifter --------------------------------------------------------------------- */

/* `value` shifted by `type` (LSL, LSR, ASR, ROR) by `amount`, *carry its carry out (left as
 * it was by a shift of 0). */
static uint32_t shift(uint32_t value, unsigned type, unsigned amount, bool *carry)
{
    if (amount == 0) {
        return value;
    }
    switch (type) {
    case 0:
        *carry = amount > 32u ? false : BIT(value, 32u - amount) != 0;
        return amount > 31u ? 0 : value << amount;
    case 1:
        *carry = amount > 32u ? false : BIT(value, amount - 1u) != 0;
        return amount > 31u ? 0 : value >> amount;
    case 2:
        *carry = BIT(value, amount > 32u ? 31u : amount - 1u) != 0;
        return (uint32_t)((int32_t)value >> (amount > 31u ? 31u : amount));
    default:
        value = ror(value, amount);
        *carry = BIT(value, 31) != 0;
        return value;
    }
}

/* Rm shifted by an immediate (LSR #0 and ASR #0 by 32, ROR #0 RRX). */
static uint32_t shift_immediate(const Arm *a, uint32_t op, bool *carry)
{
    uint32_t rm = a->r[op & 15u];
    unsigned type = (op >> 5) & 3u, amount = (op >> 7) & 31u;
    if (amount == 0) {
        if (type == 3u) {   /* RRX */
            *carry = (rm & 1u) != 0;
            return (uint32_t)a->c << 31 | rm >> 1;
        }
        amount = type == 0 ? 0 : 32u;
    }
    return shift(rm, type, amount, carry);
}

/* ---- Data processing ------------------------------------------------------------------------ */

static uint32_t add(Arm *a, uint32_t x, uint32_t y, unsigned carry, bool s)
{
    uint64_t sum = (uint64_t)x + y + carry;
    uint32_t r = (uint32_t)sum;
    if (s) {
        a->n = BIT(r, 31) != 0;
        a->z = r == 0;
        a->c = (sum >> 32) != 0;
        a->v = BIT(~(x ^ y) & (x ^ r), 31) != 0;
    }
    return r;
}

static uint32_t logic(Arm *a, uint32_t r, bool carry, bool s)
{
    if (s) {
        a->n = BIT(r, 31) != 0;
        a->z = r == 0;
        a->c = carry;
    }
    return r;
}

static void alu(Arm *a, uint32_t op, uint32_t rn, uint32_t rm, bool carry)
{
    bool s = BIT(op, 20) != 0;
    unsigned d = REG(op, 12), kind = (op >> 21) & 15u;
    uint32_t r;
    switch (kind) {
    case 0x0: case 0x8: r = logic(a, rn & rm, carry, s); break;     /* AND, TST */
    case 0x1: case 0x9: r = logic(a, rn ^ rm, carry, s); break;     /* EOR, TEQ */
    case 0x2: case 0xA: r = add(a, rn, ~rm, 1, s); break;           /* SUB, CMP */
    case 0x3: r = add(a, rm, ~rn, 1, s); break;                     /* RSB */
    case 0x4: case 0xB: r = add(a, rn, rm, 0, s); break;            /* ADD, CMN */
    case 0x5: r = add(a, rn, rm, a->c, s); break;                   /* ADC */
    case 0x6: r = add(a, rn, ~rm, a->c, s); break;                  /* SBC */
    case 0x7: r = add(a, rm, ~rn, a->c, s); break;                  /* RSC */
    case 0xC: r = logic(a, rn | rm, carry, s); break;               /* ORR */
    case 0xD: r = logic(a, rm, carry, s); break;                    /* MOV */
    case 0xE: r = logic(a, rn & ~rm, carry, s); break;              /* BIC */
    default: r = logic(a, ~rm, carry, s); break;                    /* MVN */
    }
    if (kind < 8u || kind > 11u) {
        set_reg(a, d, r);
    }
    if (s && d == 15u && has_spsr(a)) {   /* the mode's SPSR back */
        set_cpsr(a, 9u, a->spsr[BANK_OF[a->mode]]);
    }
}

/* Operand 2 an immediate (rotated), a register shifted by an immediate or by a register. */
static void data_processing(Arm *a, uint32_t op)
{
    bool carry = a->c;
    uint32_t rn = a->r[REG(op, 16)], rm;
    if (BIT(op, 25)) {
        unsigned rotate = ((op >> 8) & 15u) * 2u;
        rm = ror(op & 0xFFu, rotate);
        if (rotate != 0) {
            carry = BIT(rm, 31) != 0;
        }
    } else if (!BIT(op, 4)) {
        rm = shift_immediate(a, op, &carry);
    } else {   /* by Rs: an internal cycle, R15 read 12 bytes ahead */
        unsigned m = op & 15u;
        a->t++;
        rm = a->r[m] + (m == 15u ? 4u : 0u);
        rn += REG(op, 16) == 15u ? 4u : 0u;
        rm = shift(rm, (op >> 5) & 3u, a->r[REG(op, 8)] & 0xFFu, &carry);
    }
    alu(a, op, rn, rm, carry);
}

/* MRS, MSR, and the undocumented MOV of TST..CMN's immediates without S. */
static void status(Arm *a, uint32_t op)
{
    unsigned fields = (op >> 16) & 15u;
    bool spsr = BIT(op, 22) != 0;
    uint32_t value;
    if (!BIT(op, 21)) {
        if (BIT(op, 25)) {                                   /* MOV Rd, Rn */
            set_reg(a, REG(op, 12), a->r[REG(op, 16)]);
        } else if (BIT(op, 4)) {
            undefined(a);
        } else {                                             /* MRS */
            set_reg(a, REG(op, 12), spsr && has_spsr(a) ? a->spsr[BANK_OF[a->mode]]
                                                        : arm_cpsr(a));
        }
        return;
    }
    if (BIT(op, 25)) {
        value = ror(op & 0xFFu, ((op >> 8) & 15u) * 2u);
    } else if (BIT(op, 4)) {
        undefined(a);
        return;
    } else {
        bool carry = a->c;
        value = shift_immediate(a, op, &carry);
    }
    if (spsr) {
        set_spsr(a, fields, value);
    } else {
        set_cpsr(a, a->mode == ARM_USR ? fields & ~1u : fields, value);
    }
}

/* MUL and MLA: an internal cycle, one more for the accumulate and each significant byte of
 * Rs past the first. */
static void multiply(Arm *a, uint32_t op)
{
    uint32_t rs = a->r[REG(op, 8)], product;
    a->t += 1u + BIT(op, 21);
    a->t += (rs >> 8 != 0 && rs >> 8 != 0xFFFFFFu) + (rs >> 16 != 0 && rs >> 16 != 0xFFFFu) +
            (rs >> 24 != 0 && rs >> 24 != 0xFFu);
    product = a->r[op & 15u] * rs + (BIT(op, 21) ? a->r[REG(op, 12)] : 0u);
    if (BIT(op, 20)) {
        a->n = BIT(product, 31) != 0;
        a->z = product == 0;
    }
    if (REG(op, 16) != 15u) {
        a->r[REG(op, 16)] = product;
    }
}

static void swap(Arm *a, uint32_t op)
{
    uint32_t address = a->r[REG(op, 16)], m = op & 15u;
    uint32_t value = a->r[m] + (m == 15u ? 4u : 0u), old;
    if (BIT(op, 22)) {
        old = read_byte(a, address);
        write_byte(a, address, value);
    } else {
        old = load_word(a, address);
        write_word(a, address, value);
    }
    a->t++;
    set_reg(a, REG(op, 12), old);
}

/* Bits 27-26 00: data processing, PSR transfers, multiply, swap. */
static void group0(Arm *a, uint32_t op)
{
    if ((op & 0x02000090u) == 0x00000090u) {
        if ((op & 0x0F8000F0u) == 0x00000090u) {
            multiply(a, op);
        } else if ((op & 0x0F0000F0u) == 0x01000090u) {
            swap(a, op);
        } else {   /* ARMv4's long multiplies and halfwords */
            undefined(a);
        }
    } else if ((op & 0x01900000u) == 0x01000000u) {
        status(a, op);
    } else {
        data_processing(a, op);
    }
}

/* ---- Transfers ------------------------------------------------------------------------------- */

/* LDR, STR: the offset an immediate or a register shifted by an immediate. */
static void single(Arm *a, uint32_t op)
{
    unsigned n = REG(op, 16), d = REG(op, 12);
    uint32_t rn = a->r[n], value = 0, offset;
    bool carry = a->c;
    if (BIT(op, 25)) {
        if (BIT(op, 4)) {
            undefined(a);
            return;
        }
        offset = shift_immediate(a, op, &carry);
    } else {
        offset = op & 0xFFFu;
    }
    if (!BIT(op, 23)) {
        offset = 0u - offset;
    }
    if (BIT(op, 24)) {
        rn += offset;
    }
    if (BIT(op, 20)) {
        value = BIT(op, 22) ? read_byte(a, rn) : load_word(a, rn);
    } else {
        uint32_t rd = a->r[d] + (d == 15u ? 4u : 0u);
        if (BIT(op, 22)) {
            write_byte(a, rn, rd);
        } else {
            write_word(a, rn, rd);
        }
    }
    if (!BIT(op, 24)) {
        rn += offset;
    }
    if (!BIT(op, 24) || BIT(op, 21)) {
        set_reg(a, n, rn);
    }
    if (BIT(op, 20)) {
        a->t++;
        set_reg(a, d, value);
    }
}

/* LDM, STM: an empty list moves R15 and steps 64 bytes; S moves USR's registers (or, with
 * R15 loaded, restores the SPSR). */
static void block(Arm *a, uint32_t op)
{
    unsigned n = REG(op, 16), list = op & 0xFFFFu, count = 0, m, mode = a->mode;
    bool load = BIT(op, 20) != 0, writeback = BIT(op, 21) != 0, user = false;
    uint32_t rn = a->r[n], end;
    for (m = list; m != 0; m &= m - 1u) {
        count++;
    }
    if (count == 0) {
        count = 16;
    }
    end = BIT(op, 23) ? rn + count * 4u : rn - count * 4u;
    switch ((op >> 23) & 3u) {
    case 0: rn = rn - count * 4u + 4u; break;   /* DA */
    case 1: break;                              /* IA */
    case 2: rn -= count * 4u; break;            /* DB */
    default: rn += 4u; break;                   /* IB */
    }
    if (BIT(op, 22) && (!load || !BIT(list, 15))) {
        user = true;
        set_mode(a, ARM_USR);
    }
    if (writeback && load && !BIT(list, n)) {
        set_reg(a, n, end);
    }
    if (list == 0) {
        list = 0x8000u;
    }
    for (m = 0; m < 16u; m++) {
        if (!BIT(list, m)) {
            continue;
        }
        if (load) {
            set_reg(a, m, read_word(a, rn));
        } else {
            write_word(a, rn, a->r[m] + (m == 15u ? 4u : 0u));
            if (writeback && n != 15u) {
                a->r[n] = end;
            }
        }
        rn += 4u;
    }
    if (user) {
        set_mode(a, mode);
    }
    if (load) {
        a->t++;
        if (BIT(op, 22) && BIT(list, 15) && has_spsr(a)) {
            set_cpsr(a, 9u, a->spsr[BANK_OF[a->mode]]);
        }
    }
}

static void branch(Arm *a, uint32_t op)
{
    uint32_t offset = (uint32_t)((int32_t)(op << 8) >> 6);
    if (BIT(op, 24)) {
        a->r[14] = a->r[15] - 4u;
    }
    set_pc(a, a->r[15] + offset);
}

/* Bits 27-25 111: SWI; the coprocessors' (none) undefined. */
static void software(Arm *a, uint32_t op)
{
    if (BIT(op, 24)) {
        exception(a, ARM_SVC, 0x08u);
    } else {
        undefined(a);
    }
}

/* Bits 27-25 110: the coprocessors' transfers (none) undefined. */
static void coprocessor(Arm *a, uint32_t op)
{
    CORE_UNUSED(op);
    undefined(a);
}

typedef void (*ArmGroup)(Arm *a, uint32_t op);

/* By bits 27-25. */
static const ArmGroup GROUPS[8] = {
    group0, group0, single, single, block, branch, coprocessor, software,
};

/* ---- Running ---------------------------------------------------------------------------- */

void arm_init(Arm *a, const ArmBus *bus)
{
    memset(a, 0, sizeof *a);
    a->bus = *bus;
    arm_reset(a);
}

void arm_set_region(Arm *a, unsigned index, uint8_t *data, uint32_t mask, bool writable)
{
    a->region[index & 7u].data = data;
    a->region[index & 7u].mask = mask;
    a->region[index & 7u].writable = writable;
}

void arm_reset(Arm *a)
{
    memset(a->r, 0, sizeof a->r);
    memset(a->bank, 0, sizeof a->bank);
    memset(a->spsr, 0, sizeof a->spsr);
    a->n = a->z = a->c = a->v = false;
    a->mode = ARM_USR;
    a->f = true;
    a->i = false;
    a->r[15] = 4u;   /* so that the exception's return is 0 */
    exception(a, ARM_SVC, 0x00u);
    a->spsr[ARM_BANK_USR] = a->spsr[ARM_BANK_NONE] = ARM_USR;
}

void arm_run(Arm *a, uint64_t limit)
{
    while (a->t < limit) {
        uint32_t op;
        if (a->reload) {   /* the pipeline filled again: two fetches */
            a->reload = false;
            a->r[15] += 8u;
            a->t += 2u;
        } else {
            a->r[15] += 4u;
        }
        op = read_word(a, a->r[15] - 8u);
        if ((CONDITIONS[(unsigned)a->n << 3 | (unsigned)a->z << 2 | (unsigned)a->c << 1 |
                        (unsigned)a->v] >> (op >> 28)) & 1u) {
            GROUPS[(op >> 25) & 7u](a, op);
        }
    }
}
