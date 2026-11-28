/*
 * rdp/rdp_cond.c - Conditions of breakpoints (see rdp_cond.h).
 */
#include "rdp/rdp_cond.h"

#include <string.h>

#define MAX_REGISTERS 256u

typedef struct Machine {
    const uint8_t   *code;
    size_t           size, at;
    int64_t          stack[RDP_COND_STACK];
    unsigned         depth;
    const RdpTarget *target;
    RdpValue         registers[MAX_REGISTERS];
    bool             have_registers;
} Machine;

static bool take(Machine *m, size_t n, uint64_t *out)
{
    size_t i;
    if (m->at + n > m->size) {
        return false;
    }
    *out = 0;
    for (i = 0; i < n; i++) {
        *out |= (uint64_t)m->code[m->at + i] << (8 * i);
    }
    m->at += n;
    return true;
}

static bool push(Machine *m, int64_t v)
{
    if (m->depth >= RDP_COND_STACK) {
        return false;
    }
    m->stack[m->depth++] = v;
    return true;
}

static bool pop(Machine *m, int64_t *v)
{
    if (m->depth == 0) {
        return false;
    }
    *v = m->stack[--m->depth];
    return true;
}

static uint64_t mask(unsigned bits)
{
    return bits >= 64 ? ~(uint64_t)0 : (((uint64_t)1 << bits) - 1);
}

static bool reg(Machine *m)
{
    uint64_t r, bit, width;
    const RdpDescription *d = m->target->describe(m->target->user);
    if (!take(m, 1, &r) || !take(m, 1, &bit) || !take(m, 1, &width) || r >= d->register_count ||
        r >= MAX_REGISTERS) {
        return false;
    }
    if (!m->have_registers) {
        m->target->read_registers(m->target->user, m->registers);
        m->have_registers = true;
    }
    return push(m, (int64_t)((rdp_value_u64(&m->registers[r]) >> bit) & mask((unsigned)width)));
}

static bool load(Machine *m)
{
    uint64_t space, size, is_signed;
    int64_t address;
    uint8_t bytes[8];
    RdpAddress at;
    uint64_t v = 0;
    unsigned i;
    if (!take(m, 1, &space) || !take(m, 1, &size) || !take(m, 1, &is_signed) || size == 0 ||
        size > 8 || !pop(m, &address)) {
        return false;
    }
    at.space = (uint8_t)space;
    at.segment = (uint32_t)((uint64_t)address >> 32);
    at.offset = (uint64_t)address & 0xFFFFFFFFu;
    if (!m->target->read_memory(m->target->user, &at, bytes, (uint32_t)size)) {
        return false;
    }
    for (i = (unsigned)size; i > 0; i--) {
        v = v << 8 | bytes[i - 1];
    }
    if (is_signed && size < 8 && (v >> (size * 8 - 1) & 1)) {
        v |= ~mask((unsigned)size * 8);
    }
    return push(m, (int64_t)v);
}

/* a op b of the binary operators; false for a division by zero. */
static bool binary(unsigned op, int64_t a, int64_t b, int64_t *out)
{
    uint64_t ua = (uint64_t)a, ub = (uint64_t)b;
    switch (op) {
    case RDP_OP_ADD:  *out = (int64_t)(ua + ub); return true;
    case RDP_OP_SUB:  *out = (int64_t)(ua - ub); return true;
    case RDP_OP_MUL:  *out = (int64_t)(ua * ub); return true;
    case RDP_OP_DIV:   /* b == -1 apart: the smallest number divided by it overflows */
        *out = b == -1 ? (int64_t)(0 - ua) : b != 0 ? a / b : 0;
        return b != 0;
    case RDP_OP_MOD:
        *out = b == -1 || b == 0 ? 0 : a % b;
        return b != 0;
    case RDP_OP_UDIV:
        *out = ub != 0 ? (int64_t)(ua / ub) : 0;
        return ub != 0;
    case RDP_OP_UMOD:
        *out = ub != 0 ? (int64_t)(ua % ub) : 0;
        return ub != 0;
    case RDP_OP_SHL:  *out = (int64_t)(ua << (ub & 63)); return true;
    case RDP_OP_SHR:  *out = a >> (ub & 63); return true;
    case RDP_OP_USHR: *out = (int64_t)(ua >> (ub & 63)); return true;
    case RDP_OP_AND:  *out = a & b; return true;
    case RDP_OP_OR:   *out = a | b; return true;
    case RDP_OP_XOR:  *out = a ^ b; return true;
    case RDP_OP_EQ:   *out = a == b; return true;
    case RDP_OP_NE:   *out = a != b; return true;
    case RDP_OP_LT:   *out = a < b; return true;
    case RDP_OP_LE:   *out = a <= b; return true;
    case RDP_OP_GT:   *out = a > b; return true;
    case RDP_OP_GE:   *out = a >= b; return true;
    case RDP_OP_ULT:  *out = ua < ub; return true;
    case RDP_OP_ULE:  *out = ua <= ub; return true;
    case RDP_OP_UGT:  *out = ua > ub; return true;
    case RDP_OP_UGE:  *out = ua >= ub; return true;
    case RDP_OP_LAND: *out = a != 0 && b != 0; return true;
    default:          *out = a != 0 || b != 0; return true;   /* LOR */
    }
}

static bool step(Machine *m)
{
    uint64_t op, k;
    int64_t a, b;
    if (!take(m, 1, &op)) {
        return false;
    }
    switch (op) {
    case RDP_OP_CONST: return take(m, 8, &k) && push(m, (int64_t)k);
    case RDP_OP_REG:   return reg(m);
    case RDP_OP_LOAD:  return load(m);
    case RDP_OP_DUP:   return pop(m, &a) && push(m, a) && push(m, a);
    case RDP_OP_SWAP:  return pop(m, &b) && pop(m, &a) && push(m, b) && push(m, a);
    case RDP_OP_DROP:  return pop(m, &a);
    case RDP_OP_SEXT:
    case RDP_OP_ZEXT: {
        uint64_t v;
        if (!take(m, 1, &k) || k == 0 || k > 64 || !pop(m, &a)) {
            return false;
        }
        v = (uint64_t)a & mask((unsigned)k);
        if (op == RDP_OP_SEXT && k < 64 && (v >> (k - 1) & 1)) {
            v |= ~mask((unsigned)k);
        }
        return push(m, (int64_t)v);
    }
    case RDP_OP_NEG:   return pop(m, &a) && push(m, (int64_t)(0 - (uint64_t)a));
    case RDP_OP_NOT:   return pop(m, &a) && push(m, a == 0);
    case RDP_OP_BNOT:  return pop(m, &a) && push(m, ~a);
    default:
        if (op < RDP_OP_ADD || op >= RDP_OP_COUNT || !pop(m, &b) || !pop(m, &a)) {
            return false;
        }
        return binary((unsigned)op, a, b, &a) && push(m, a);
    }
}

bool rdp_condition_eval(const uint8_t *code, size_t size, const RdpTarget *target, bool *holds)
{
    Machine m;
    int64_t result;
    memset(&m, 0, sizeof(m));
    m.code = code;
    m.size = size;
    m.target = target;
    while (m.at < m.size) {
        if (!step(&m)) {
            return false;
        }
    }
    if (!pop(&m, &result)) {
        return false;
    }
    *holds = result != 0;
    return true;
}
