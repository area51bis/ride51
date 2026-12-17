/*
 * emu/upd7725/upd7725.c - NEC's µPD7725 and µPD96050 (see upd7725.h).
 *
 * The instruction set as ares's uPD96050 (its flags, the DP modifiers,
 * the carry of SBB and ADC taken from the other accumulator's flags).
 */
#include "emu/upd7725/upd7725.h"

#include <string.h>

const Upd7725Model upd7725_models[2] = {
    { "uPD7725", 0x07FFu, 0x03FFu, 0x00FFu, 2048u, 1024u, 512u },
    { "uPD96050", 0x3FFFu, 0x07FFu, 0x07FFu, 16384u, 2048u, 4096u },
};

#define SR_KEPT  0x907Cu   /* LD to SR leaves RQM and DRS (and bits 2-6, read 0) */
#define SR_BITS  0xFF83u
#define DP_HIGH  0x00F0u
#define DP_LOW   0x000Fu
#define PC_HIGH  0x2000u   /* the µPD96050's high half */

/* The jumps' conditions, by BRCH 080h-0BFh: what is tested, its mask, the value that jumps. */
enum { ON_NEVER, ON_FLAGS_A, ON_FLAGS_B, ON_DP, ON_DP_NOT, ON_SR, ON_ALWAYS };

typedef struct Condition {
    uint8_t  on;
    uint16_t mask, want;
} Condition;

#define FLAG_JUMPS(f) \
    { ON_FLAGS_A, f, 0 }, { ON_NEVER, 0, 0 }, { ON_FLAGS_A, f, f }, { ON_NEVER, 0, 0 }, \
    { ON_FLAGS_B, f, 0 }, { ON_NEVER, 0, 0 }, { ON_FLAGS_B, f, f }, { ON_NEVER, 0, 0 }

static const Condition CONDITIONS[64] = {
    FLAG_JUMPS(UPD7725_C), FLAG_JUMPS(UPD7725_Z), FLAG_JUMPS(UPD7725_OV0),
    FLAG_JUMPS(UPD7725_OV1), FLAG_JUMPS(UPD7725_S0), FLAG_JUMPS(UPD7725_S1),
    { ON_DP, DP_LOW, 0 }, { ON_DP_NOT, DP_LOW, 0 },               /* JDPL0, JDPLN0 */
    { ON_DP, DP_LOW, DP_LOW }, { ON_DP_NOT, DP_LOW, DP_LOW },     /* JDPLF, JDPLNF */
    { ON_ALWAYS, 0, 0 }, { ON_NEVER, 0, 0 }, { ON_NEVER, 0, 0 }, { ON_NEVER, 0, 0 },
    { ON_ALWAYS, 0, 0 }, { ON_NEVER, 0, 0 }, { ON_NEVER, 0, 0 }, { ON_NEVER, 0, 0 },
    /* JNSIAK, JSIAK, JNSOAK, JSOAK: the acknowledges read 0 */
    { ON_SR, UPD7725_SR_RQM, 0 }, { ON_NEVER, 0, 0 },             /* JNRQM */
    { ON_SR, UPD7725_SR_RQM, UPD7725_SR_RQM }, { ON_NEVER, 0, 0 } /* JRQM */
};

#define BRCH_CONDITIONS 0x080u
#define BRCH_JNRQM      0x0BCu
#define BRCH_JRQM       0x0BEu

size_t upd7725_firmware_size(const Upd7725Model *model)
{
    return (size_t)model->program_words * 3u + (size_t)model->data_words * 2u;
}

void upd7725_init(Upd7725 *c, Upd7725Revision revision)
{
    unsigned i;
    memset(c, 0, sizeof *c);
    c->model = &upd7725_models[revision];
    c->pc_mask = c->model->pc_mask;
    c->rp_mask = c->model->rp_mask;
    c->dp_mask = c->model->dp_mask;
    c->ram_mask = c->model->ram_bytes - 2u;
    c->ram = c->own_ram;
    for (i = 0; i < UPD7725_PROGRAM_MAX; i++) {
        upd7725_set_word(c, i, 0);
    }
    upd7725_reset(c);
}

/* ---- Decoding ---------------------------------------------------------------------- */

/* OP's moves that are not a plain register's. */
enum { S_ROM = 16, S_SA1, S_DR_RQM, S_SR, S_RAM };
enum { D_DP = 16, D_RP, D_DR, D_SR, D_K_ROM, D_L_RAM, D_RAM };

static const uint8_t SOURCES[16] = {
    UPD7725_TRB, UPD7725_A, UPD7725_B, UPD7725_TR, UPD7725_DP, UPD7725_RP, S_ROM, S_SA1,
    S_DR_RQM, UPD7725_DR, S_SR, UPD7725_SI, UPD7725_SI, UPD7725_K, UPD7725_L, S_RAM
};

static const uint8_t DESTINATIONS[16] = {
    UPD7725_NONE, UPD7725_A, UPD7725_B, UPD7725_TR, D_DP, D_RP, D_DR, D_SR,
    UPD7725_SO, UPD7725_SO, UPD7725_K, D_K_ROM, D_L_RAM, UPD7725_L, UPD7725_TRB, D_RAM
};

enum { TYPE_OP, TYPE_RT, TYPE_JP, TYPE_LD };

/* DPL's change of DP's low nibble (none, DPINC, DPDEC, DPCLR); its high bits but 4-7 lost
 * when it changes (as ares). */
static const uint8_t DP_ADD[4] = { 0, 1, DP_LOW, 0 };
static const uint8_t DP_KEEP[4] = { DP_LOW, DP_LOW, DP_LOW, 0 };

void upd7725_set_word(Upd7725 *c, unsigned address, uint32_t w)
{
    Upd7725Op *o = &c->program[address & (UPD7725_PROGRAM_MAX - 1u)];
    unsigned dst = w & 15u;
    memset(o, 0, sizeof *o);
    o->type = (uint8_t)((w >> 22) & 3u);
    switch (o->type) {
    case TYPE_JP:
        o->brch = (uint16_t)((w >> 13) & 0x1FFu);
        o->value = (uint16_t)(((w & 3u) << 11) | ((w >> 2) & 0x7FFu));
        break;
    case TYPE_LD:
        o->dst = DESTINATIONS[dst];
        o->value = (uint16_t)(w >> 6);
        break;
    default:   /* OP, RT */
        o->src = SOURCES[(w >> 4) & 15u];
        o->dst = DESTINATIONS[dst];
        o->alu = (uint8_t)((w >> 16) & 15u);
        o->psel = (uint8_t)((w >> 20) & 3u);
        o->asl = (uint8_t)((w >> 15) & 1u);
        o->dp_low = DP_LOW;
        o->dp_high = (uint16_t)~DP_LOW;
        if (dst != 4u) {
            o->dp_add = DP_ADD[(w >> 13) & 3u];
            o->dp_low = DP_KEEP[(w >> 13) & 3u];
            o->dp_high = ((w >> 13) & 3u) != 0 ? DP_HIGH : (uint16_t)~DP_LOW;
            o->dphm = (uint8_t)(((w >> 9) & 15u) << 4);
        }
        o->rpdcr = (uint8_t)(dst != 5u && (w & 0x100u));
        break;
    }
}

void upd7725_load(Upd7725 *c, const uint8_t *firmware)
{
    const uint8_t *data = firmware + (size_t)c->model->program_words * 3u;
    unsigned i;
    for (i = 0; i < c->model->program_words; i++) {
        const uint8_t *w = firmware + i * 3u;
        upd7725_set_word(c, i, w[0] | (uint32_t)w[1] << 8 | (uint32_t)w[2] << 16);
    }
    for (i = 0; i < c->model->data_words; i++) {
        c->data[i] = (uint16_t)(data[i * 2u] | data[i * 2u + 1u] << 8);
    }
}

void upd7725_set_ram(Upd7725 *c, uint8_t *ram)
{
    c->ram = ram;
}

void upd7725_reset(Upd7725 *c)
{
    memset(c->stack, 0, sizeof c->stack);
    memset(c->r, 0, sizeof c->r);
    c->pc = c->sp = 0;
    c->flags[0] = c->flags[1] = 0;
}

/* ---- Memory ----------------------------------------------------------------------- */

static uint16_t ram_word(const Upd7725 *c, unsigned word)
{
    unsigned at = (word * 2u) & c->ram_mask;
    return (uint16_t)(c->ram[at] | c->ram[at + 1u] << 8);
}

static void set_ram_word(Upd7725 *c, unsigned word, uint16_t value)
{
    unsigned at = (word * 2u) & c->ram_mask;
    c->ram[at] = (uint8_t)value;
    c->ram[at + 1u] = (uint8_t)(value >> 8);
}

/* SR as read: DRS 0 while DR is 8 bits. */
static uint16_t sr_value(const Upd7725 *c)
{
    uint16_t sr = c->r[UPD7725_SR];
    return (uint16_t)(sr & ~((sr & UPD7725_SR_DRC) ? UPD7725_SR_DRS : 0u));
}

/* ---- Instructions ----------------------------------------------------------------- */

static uint16_t special_source(Upd7725 *c, unsigned src)
{
    switch (src) {
    case S_ROM: return c->data[c->r[UPD7725_RP]];
    case S_SA1: return (uint16_t)(0x8000u - ((c->flags[0] >> 5) & 1u));   /* A's S1 */
    case S_DR_RQM: c->r[UPD7725_SR] |= UPD7725_SR_RQM; return c->r[UPD7725_DR];
    case S_SR: return sr_value(c);
    default: return ram_word(c, c->r[UPD7725_DP]);
    }
}

static void special_move(Upd7725 *c, unsigned dst, uint16_t id)
{
    switch (dst) {
    case D_DP: c->r[UPD7725_DP] = (uint16_t)(id & c->dp_mask); break;
    case D_RP: c->r[UPD7725_RP] = (uint16_t)(id & c->rp_mask); break;
    case D_DR: c->r[UPD7725_DR] = id; c->r[UPD7725_SR] |= UPD7725_SR_RQM; break;
    case D_SR:
        c->r[UPD7725_SR] = (uint16_t)(((sr_value(c) & SR_KEPT) | (id & ~SR_KEPT)) & SR_BITS);
        break;
    case D_K_ROM: c->r[UPD7725_K] = id; c->r[UPD7725_L] = c->data[c->r[UPD7725_RP]]; break;
    case D_L_RAM:
        c->r[UPD7725_L] = id;
        c->r[UPD7725_K] = ram_word(c, c->r[UPD7725_DP] | 0x40u);
        break;
    default: set_ram_word(c, c->r[UPD7725_DP], id); break;
    }
}

static void move(Upd7725 *c, unsigned dst, uint16_t id)
{
    if (dst < UPD7725_REGS) {
        c->r[dst] = id;
    } else {
        special_move(c, dst, id);
    }
}

/* ---- The ALU: an operation a function, its flags as it sets them ---------------------- */

/* Z, S0, and S1 (S0 unless OV1 was set). */
CORE_FORCE_INLINE unsigned sign_flags(unsigned old, unsigned r)
{
    unsigned s0 = r >> 15;
    unsigned s1 = (old & UPD7725_OV1) ? (old >> 5) & 1u : s0;
    return (r == 0 ? UPD7725_Z : 0u) | s0 << 4 | s1 << 5;
}

/* The logic operations: OV0, OV1 and C cleared. */
CORE_FORCE_INLINE void logic(Upd7725 *c, unsigned asl, unsigned r)
{
    r &= 0xFFFFu;
    c->flags[asl] = sign_flags(c->flags[asl], r);
    c->r[UPD7725_A + asl] = (uint16_t)r;
}

/* The sums: OV0 and C from the sum; OV1 set by an overflow, cleared by a second one that
 * brings the sign back. `add` 1 for a sum, 0 for a difference. */
CORE_FORCE_INLINE void sum(Upd7725 *c, unsigned asl, unsigned q, unsigned p, unsigned r,
                           unsigned add)
{
    unsigned old = c->flags[asl], flag, overflow, ov0, ov1 = (old >> 1) & 1u;
    r &= 0xFFFFu;
    flag = sign_flags(old, r);
    overflow = (q ^ r) & (p ^ (add ? r : q));
    ov0 = (overflow >> 15) & 1u;
    ov1 = ov0 ? (ov1 ^ 1u) | (((flag >> 4) ^ (flag >> 5) ^ 1u) & 1u) : ov1;
    c->flags[asl] = flag | ov0 | ov1 << 1 | ((((q ^ p ^ r) ^ overflow) >> 12) & UPD7725_C);
    c->r[UPD7725_A + asl] = (uint16_t)r;
}

/* The shifts by one: C the bit shifted out. */
CORE_FORCE_INLINE void shift(Upd7725 *c, unsigned asl, unsigned r, unsigned out)
{
    r &= 0xFFFFu;
    c->flags[asl] = sign_flags(c->flags[asl], r) | out << 3;
    c->r[UPD7725_A + asl] = (uint16_t)r;
}

#define ACC(c, asl)   ((unsigned)(c)->r[UPD7725_A + (asl)])
#define CARRY(c, asl) (((c)->flags[(asl) ^ 1u] >> 3) & 1u)   /* the other's C */

static void alu_or(Upd7725 *c, unsigned asl, unsigned p) { logic(c, asl, ACC(c, asl) | p); }
static void alu_and(Upd7725 *c, unsigned asl, unsigned p) { logic(c, asl, ACC(c, asl) & p); }
static void alu_xor(Upd7725 *c, unsigned asl, unsigned p) { logic(c, asl, ACC(c, asl) ^ p); }

static void alu_sub(Upd7725 *c, unsigned asl, unsigned p)
{
    unsigned q = ACC(c, asl);
    sum(c, asl, q, p, q - p, 0);
}

static void alu_add(Upd7725 *c, unsigned asl, unsigned p)
{
    unsigned q = ACC(c, asl);
    sum(c, asl, q, p, q + p, 1);
}

static void alu_sbb(Upd7725 *c, unsigned asl, unsigned p)
{
    unsigned q = ACC(c, asl);
    sum(c, asl, q, p, q - p - CARRY(c, asl), 0);
}

static void alu_adc(Upd7725 *c, unsigned asl, unsigned p)
{
    unsigned q = ACC(c, asl);
    sum(c, asl, q, p, q + p + CARRY(c, asl), 1);
}

static void alu_dec(Upd7725 *c, unsigned asl, unsigned p)
{
    unsigned q = ACC(c, asl);
    CORE_UNUSED(p);
    sum(c, asl, q, 1, q - 1u, 0);
}

static void alu_inc(Upd7725 *c, unsigned asl, unsigned p)
{
    unsigned q = ACC(c, asl);
    CORE_UNUSED(p);
    sum(c, asl, q, 1, q + 1u, 1);
}

static void alu_cmp(Upd7725 *c, unsigned asl, unsigned p)
{
    CORE_UNUSED(p);
    logic(c, asl, ~ACC(c, asl));
}

static void alu_shr1(Upd7725 *c, unsigned asl, unsigned p)
{
    unsigned q = ACC(c, asl);
    CORE_UNUSED(p);
    shift(c, asl, (q >> 1) | (q & 0x8000u), q & 1u);
}

static void alu_shl1(Upd7725 *c, unsigned asl, unsigned p)
{
    unsigned q = ACC(c, asl);
    CORE_UNUSED(p);
    shift(c, asl, (q << 1) | CARRY(c, asl), q >> 15);
}

static void alu_shl2(Upd7725 *c, unsigned asl, unsigned p)
{
    CORE_UNUSED(p);
    logic(c, asl, (ACC(c, asl) << 2) | 3u);
}

static void alu_shl4(Upd7725 *c, unsigned asl, unsigned p)
{
    CORE_UNUSED(p);
    logic(c, asl, (ACC(c, asl) << 4) | 15u);
}

static void alu_xchg(Upd7725 *c, unsigned asl, unsigned p)
{
    unsigned q = ACC(c, asl);
    CORE_UNUSED(p);
    logic(c, asl, (q << 8) | (q >> 8));
}

typedef void (*AluOp)(Upd7725 *c, unsigned asl, unsigned p);

static const AluOp ALU[16] = {
    NULL, alu_or, alu_and, alu_xor, alu_sub, alu_add, alu_sbb, alu_adc, alu_dec, alu_inc,
    alu_cmp, alu_shr1, alu_shl1, alu_shl2, alu_shl4, alu_xchg
};

/* OP (and RT's first half). */
static void op(Upd7725 *c, const Upd7725Op *o)
{
    uint16_t idb = o->src < UPD7725_REGS ? c->r[o->src] : special_source(c, o->src);
    if (o->alu != 0) {
        unsigned p;   /* M and N: the product of the previous instruction's K and L */
        int32_t product;
        switch (o->psel) {
        case 0: p = ram_word(c, c->r[UPD7725_DP]); break;
        case 1: p = idb; break;
        case 2:
            product = (int32_t)(int16_t)c->r[UPD7725_K] * (int16_t)c->r[UPD7725_L];
            p = (uint16_t)(product >> 15);
            break;
        default:
            product = (int32_t)(int16_t)c->r[UPD7725_K] * (int16_t)c->r[UPD7725_L];
            p = (uint16_t)((uint32_t)product << 1);
            break;
        }
        ALU[o->alu](c, o->asl, p);
    }
    move(c, o->dst, idb);
    {
        unsigned dp = c->r[UPD7725_DP];
        dp = ((dp & o->dp_high) | ((dp + o->dp_add) & o->dp_low)) ^ o->dphm;
        c->r[UPD7725_DP] = (uint16_t)(dp & c->dp_mask);
        c->r[UPD7725_RP] = (uint16_t)((c->r[UPD7725_RP] - o->rpdcr) & c->rp_mask);
    }
}

static bool condition(const Upd7725 *c, unsigned brch)
{
    const Condition *k;
    if (brch < BRCH_CONDITIONS || brch >= BRCH_CONDITIONS + 64u) {
        return false;
    }
    k = &CONDITIONS[brch - BRCH_CONDITIONS];
    switch (k->on) {
    case ON_FLAGS_A: return (c->flags[0] & k->mask) == k->want;
    case ON_FLAGS_B: return (c->flags[1] & k->mask) == k->want;
    case ON_DP: return (c->r[UPD7725_DP] & k->mask) == k->want;
    case ON_DP_NOT: return (c->r[UPD7725_DP] & k->mask) != k->want;
    case ON_SR: return (c->r[UPD7725_SR] & k->mask) == k->want;
    case ON_ALWAYS: return true;
    default: return false;
    }
}

/* JP; true when it waits for the host (RQM tested, jumping to itself). */
CORE_FORCE_INLINE bool jump(Upd7725 *c, unsigned *pc, const Upd7725Op *o)
{
    unsigned brch = o->brch, mask = c->pc_mask, to = (*pc & PC_HIGH) | o->value;
    switch (brch) {
    case 0x000: *pc = c->r[UPD7725_SO] & mask; return false;                /* JMPSO */
    case 0x100: *pc = to & ~PC_HIGH & mask; return false;                   /* LJMP */
    case 0x101: *pc = (to | PC_HIGH) & mask; return false;                  /* HJMP */
    case 0x140: case 0x141:                                                   /* LCALL, HCALL */
        c->stack[c->sp] = (uint16_t)*pc;
        c->sp = (c->sp + 1u) & 15u;
        *pc = (brch & 1u ? to | PC_HIGH : to & ~PC_HIGH) & mask;
        return false;
    default:
        if (!condition(c, brch)) {
            return false;
        }
        to &= mask;
        if ((brch == BRCH_JRQM || brch == BRCH_JNRQM) && to == ((*pc - 1u) & mask)) {
            *pc = to;
            return true;
        }
        *pc = to;
        return false;
    }
}

void upd7725_run(Upd7725 *c, uint64_t cycles)
{
    unsigned mask = c->pc_mask, pc = c->pc;   /* PC in a register */
    while (cycles != 0) {
        const Upd7725Op *o = &c->program[pc];
        pc = (pc + 1u) & mask;
        cycles--;
        switch (o->type) {
        case TYPE_OP: case TYPE_RT:
            op(c, o);
            if (o->type == TYPE_RT) {
                c->sp = (c->sp - 1u) & 15u;
                pc = c->stack[c->sp] & mask;
            }
            break;
        case TYPE_JP:
            if (jump(c, &pc, o)) {
                cycles = 0;   /* it would only loop until the host turns RQM */
            }
            break;
        default:
            move(c, o->dst, o->value);
            break;
        }
    }
    c->pc = pc;
}

/* ---- The host's side ----------------------------------------------------------------- */

uint8_t upd7725_read_sr(const Upd7725 *c)
{
    return (uint8_t)(sr_value(c) >> 8);
}

uint8_t upd7725_read_dr(Upd7725 *c)
{
    if (c->r[UPD7725_SR] & UPD7725_SR_DRC) {
        c->r[UPD7725_SR] &= (uint16_t)~UPD7725_SR_RQM;
        return (uint8_t)c->r[UPD7725_DR];
    }
    if (!(c->r[UPD7725_SR] & UPD7725_SR_DRS)) {
        c->r[UPD7725_SR] |= UPD7725_SR_DRS;
        return (uint8_t)c->r[UPD7725_DR];
    }
    c->r[UPD7725_SR] &= (uint16_t)~(UPD7725_SR_RQM | UPD7725_SR_DRS);
    return (uint8_t)(c->r[UPD7725_DR] >> 8);
}

void upd7725_write_dr(Upd7725 *c, uint8_t value)
{
    if (c->r[UPD7725_SR] & UPD7725_SR_DRC) {
        c->r[UPD7725_SR] &= (uint16_t)~UPD7725_SR_RQM;
        c->r[UPD7725_DR] = (uint16_t)((c->r[UPD7725_DR] & 0xFF00u) | value);
    } else if (!(c->r[UPD7725_SR] & UPD7725_SR_DRS)) {
        c->r[UPD7725_SR] |= UPD7725_SR_DRS;
        c->r[UPD7725_DR] = (uint16_t)((c->r[UPD7725_DR] & 0xFF00u) | value);
    } else {
        c->r[UPD7725_SR] &= (uint16_t)~(UPD7725_SR_RQM | UPD7725_SR_DRS);
        c->r[UPD7725_DR] = (uint16_t)((c->r[UPD7725_DR] & 0x00FFu) | value << 8);
    }
}

uint8_t upd7725_read_ram(const Upd7725 *c, unsigned address)
{
    return c->ram[address & (c->model->ram_bytes - 1u)];
}

void upd7725_write_ram(Upd7725 *c, unsigned address, uint8_t value)
{
    c->ram[address & (c->model->ram_bytes - 1u)] = value;
}
