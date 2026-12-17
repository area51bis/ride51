/*
 * emu/w65816/w65816_exec.h - The 65816's instructions, for one mode.
 *
 * Included by w65816.c once per mode, with W_E (emulation mode), W_M8
 * and W_X8 (8-bit accumulator and index registers) 0 or 1 and W_SUFFIX
 * the functions' suffix; it defines execute<suffix> and
 * interrupt<suffix>. Not a header of its own: it uses w65816.c's bus
 * and helpers.
 *
 * An addressing mode is a function running the cycles before the
 * operand's access (am_*) and giving its address; the operation's
 * macros (READ_M, WRITE_M, RMW_M, ...) make the accesses at the mode's
 * width, the second byte at the next address in the bank (ZERO: the
 * direct page and the stack) or across it (BANK). The cycles are the
 * chip's (WDC's datasheet, table 5-7):
 *
 *   dp modes       a cycle more when the direct page's low byte is not 0
 *   abs,X (dp),Y   a cycle more for a write, a read-modify-write, a
 *                  16-bit index, or a page crossed by an 8-bit index
 *   emulation      the old instructions keep S in page 1 and, with the
 *                  direct page's low byte 0, the direct page's
 *                  addresses in its page; the new ones (PEA, PEI, PER,
 *                  PHD, PLD, PLB, JSL, RTL, JSR (a,X), TCS) run with S's
 *                  16 bits and put its high byte back to 01h
 *   RMW            read, an internal cycle (the emulation mode's
 *                  dummy write is not on the bus), write
 */

#define T(name) W65816_CAT(name, W_SUFFIX)

#if W_M8
#  define MBITS 8u
#else
#  define MBITS 16u
#endif
#if W_X8
#  define XBITS 8u
#else
#  define XBITS 16u
#endif
#define MMASK ((1u << MBITS) - 1u)
#define MSIGN (1u << (MBITS - 1u))
#define XMASK ((1u << XBITS) - 1u)
#define XSIGN (1u << (XBITS - 1u))
#define AV    ((unsigned)A & MMASK)
#define SETA(v) (A = (uint16_t)(((unsigned)A & ~MMASK) | ((unsigned)(v) & MMASK)))

/* ---- Stack and direct page ----------------------------------------------------- */

CORE_FORCE_INLINE void T(push)(W65816 *c, uint8_t value)
{
    wr(c, S, value);
#if W_E
    S = (uint16_t)(0x0100u | ((S - 1u) & 0xFFu));
#else
    S--;
#endif
}

CORE_FORCE_INLINE uint8_t T(pull)(W65816 *c)
{
#if W_E
    S = (uint16_t)(0x0100u | ((S + 1u) & 0xFFu));
#else
    S++;
#endif
    return rd(c, S);
}

/* After a new instruction's stack accesses: S back in page 1. */
CORE_FORCE_INLINE void T(fix_s)(W65816 *c)
{
#if W_E
    S = (uint16_t)(0x0100u | (S & 0xFFu));
#else
    CORE_UNUSED(c);
#endif
}

/* The direct page's address at `offset`, as the old instructions make it. */
CORE_FORCE_INLINE uint32_t T(direct)(const W65816 *c, unsigned offset)
{
#if W_E
    if ((D & 0xFFu) == 0) {
        return D | (offset & 0xFFu);
    }
#endif
    return (uint16_t)(D + offset);
}

/* The direct page's low byte not 0: a cycle more. */
CORE_FORCE_INLINE void T(dp_cycle)(W65816 *c)
{
    if (D & 0xFFu) {
        io(c);
    }
}

/* An index read: a cycle more for a 16-bit index or a page crossed. */
CORE_FORCE_INLINE void T(index_cycle)(W65816 *c, uint16_t base, uint16_t index)
{
#if W_X8
    if ((base ^ (uint16_t)(base + index)) & 0xFF00u) {
        io(c);
    }
#else
    CORE_UNUSED(base);
    CORE_UNUSED(index);
    io(c);
#endif
}

/* ---- Addressing modes --------------------------------------------------------- */

CORE_FORCE_INLINE uint16_t T(word)(W65816 *c)
{
    unsigned lo = fetch(c);
    return (uint16_t)(lo | (unsigned)fetch(c) << 8);
}

CORE_FORCE_INLINE uint32_t T(am_abs)(W65816 *c)
{
    return DB | T(word)(c);
}

CORE_FORCE_INLINE uint32_t T(am_abi_r)(W65816 *c, uint16_t index)
{
    uint16_t base = T(word)(c);
    T(index_cycle)(c, base, index);
    return (DB + base + index) & BANK;
}

CORE_FORCE_INLINE uint32_t T(am_abi_w)(W65816 *c, uint16_t index)
{
    uint16_t base = T(word)(c);
    io(c);
    return (DB + base + index) & BANK;
}

CORE_FORCE_INLINE uint32_t T(am_long)(W65816 *c)
{
    uint32_t lo = T(word)(c);
    return lo | (uint32_t)fetch(c) << 16;
}

CORE_FORCE_INLINE uint32_t T(am_longx)(W65816 *c)
{
    return (T(am_long)(c) + X) & BANK;
}

CORE_FORCE_INLINE uint32_t T(am_dp)(W65816 *c)
{
    unsigned u = fetch(c);
    T(dp_cycle)(c);
    return (uint16_t)(D + u);
}

CORE_FORCE_INLINE uint32_t T(am_dpi_x)(W65816 *c, uint16_t index)
{
    unsigned u = fetch(c);
    T(dp_cycle)(c);
    io(c);
    return T(direct)(c, u + index);
}

/* A pointer in the direct page, the old way. */
CORE_FORCE_INLINE uint16_t T(pointer)(W65816 *c, unsigned offset)
{
    unsigned lo = rd(c, T(direct)(c, offset));
    return (uint16_t)(lo | (unsigned)rd(c, T(direct)(c, offset + 1u)) << 8);
}

CORE_FORCE_INLINE uint32_t T(am_ind)(W65816 *c)
{
    unsigned u = fetch(c);
    T(dp_cycle)(c);
    return DB | T(pointer)(c, u);
}

CORE_FORCE_INLINE uint32_t T(am_indx)(W65816 *c)
{
    unsigned u = fetch(c);
    T(dp_cycle)(c);
    io(c);
    return DB | T(pointer)(c, u + X);
}

CORE_FORCE_INLINE uint32_t T(am_indy_r)(W65816 *c)
{
    unsigned u = fetch(c);
    uint16_t base;
    T(dp_cycle)(c);
    base = T(pointer)(c, u);
    T(index_cycle)(c, base, Y);
    return (DB + base + Y) & BANK;
}

CORE_FORCE_INLINE uint32_t T(am_indy_w)(W65816 *c)
{
    unsigned u = fetch(c);
    uint16_t base;
    T(dp_cycle)(c);
    base = T(pointer)(c, u);
    io(c);
    return (DB + base + Y) & BANK;
}

/* [dp]: a 24-bit pointer, read with the direct page's 16 bits. */
CORE_FORCE_INLINE uint32_t T(am_indl)(W65816 *c)
{
    unsigned u = fetch(c);
    uint32_t lo, mid;
    T(dp_cycle)(c);
    lo = rd(c, (uint16_t)(D + u));
    mid = rd(c, (uint16_t)(D + u + 1u));
    return lo | mid << 8 | (uint32_t)rd(c, (uint16_t)(D + u + 2u)) << 16;
}

CORE_FORCE_INLINE uint32_t T(am_indly)(W65816 *c)
{
    return (T(am_indl)(c) + Y) & BANK;
}

CORE_FORCE_INLINE uint32_t T(am_sr)(W65816 *c)
{
    unsigned u = fetch(c);
    io(c);
    return (uint16_t)(S + u);
}

CORE_FORCE_INLINE uint32_t T(am_sriy)(W65816 *c)
{
    unsigned u = fetch(c);
    uint32_t lo, base;
    io(c);
    lo = rd(c, (uint16_t)(S + u));
    base = lo | (uint32_t)rd(c, (uint16_t)(S + u + 1u)) << 8;
    io(c);
    return (DB + base + Y) & BANK;
}

/* ---- Operations at the mode's widths ------------------------------------------- */

CORE_FORCE_INLINE void T(op_lda)(W65816 *c, unsigned v)
{
    SETA(v);
    nz(c, AV, MSIGN, MMASK);
}

CORE_FORCE_INLINE void T(op_ora)(W65816 *c, unsigned v) { T(op_lda)(c, AV | v); }
CORE_FORCE_INLINE void T(op_and)(W65816 *c, unsigned v) { T(op_lda)(c, AV & v); }
CORE_FORCE_INLINE void T(op_eor)(W65816 *c, unsigned v) { T(op_lda)(c, AV ^ v); }
CORE_FORCE_INLINE void T(op_adc)(W65816 *c, unsigned v) { SETA(add(c, AV, v, MBITS, false)); }
CORE_FORCE_INLINE void T(op_cmp)(W65816 *c, unsigned v) { compare(c, AV, v, MSIGN, MMASK); }
CORE_FORCE_INLINE void T(op_cpx)(W65816 *c, unsigned v) { compare(c, X, v, XSIGN, XMASK); }
CORE_FORCE_INLINE void T(op_cpy)(W65816 *c, unsigned v) { compare(c, Y, v, XSIGN, XMASK); }

CORE_FORCE_INLINE void T(op_sbc)(W65816 *c, unsigned v)
{
    SETA(add(c, AV, ~v & MMASK, MBITS, true));
}

CORE_FORCE_INLINE void T(op_ldx)(W65816 *c, unsigned v)
{
    X = (uint16_t)(v & XMASK);
    nz(c, X, XSIGN, XMASK);
}

CORE_FORCE_INLINE void T(op_ldy)(W65816 *c, unsigned v)
{
    Y = (uint16_t)(v & XMASK);
    nz(c, Y, XSIGN, XMASK);
}

CORE_FORCE_INLINE void T(op_bit)(W65816 *c, unsigned v)
{
    P = (uint8_t)((P & ~(FN | FV | FZ)) | ((v & MSIGN) ? FN : 0u) |
                  ((v & (MSIGN >> 1)) ? FV : 0u) | ((AV & v) ? 0u : FZ));
}

/* BIT #: Z only. */
CORE_FORCE_INLINE void T(op_bit_imm)(W65816 *c, unsigned v)
{
    P = (uint8_t)((P & ~FZ) | ((AV & v) ? 0u : FZ));
}

/* Read-modify-write: the new value. */
CORE_FORCE_INLINE unsigned T(op_asl)(W65816 *c, unsigned v)
{
    unsigned r = (v << 1) & MMASK;
    P = (uint8_t)((P & ~FC) | ((v & MSIGN) ? FC : 0u));
    nz(c, r, MSIGN, MMASK);
    return r;
}

CORE_FORCE_INLINE unsigned T(op_lsr)(W65816 *c, unsigned v)
{
    unsigned r = v >> 1;
    P = (uint8_t)((P & ~FC) | (v & 1u));
    nz(c, r, MSIGN, MMASK);
    return r;
}

CORE_FORCE_INLINE unsigned T(op_rol)(W65816 *c, unsigned v)
{
    unsigned r = ((v << 1) | (P & FC)) & MMASK;
    P = (uint8_t)((P & ~FC) | ((v & MSIGN) ? FC : 0u));
    nz(c, r, MSIGN, MMASK);
    return r;
}

CORE_FORCE_INLINE unsigned T(op_ror)(W65816 *c, unsigned v)
{
    unsigned r = (v >> 1) | ((P & FC) ? MSIGN : 0u);
    P = (uint8_t)((P & ~FC) | (v & 1u));
    nz(c, r, MSIGN, MMASK);
    return r;
}

CORE_FORCE_INLINE unsigned T(op_inc)(W65816 *c, unsigned v)
{
    unsigned r = (v + 1u) & MMASK;
    nz(c, r, MSIGN, MMASK);
    return r;
}

CORE_FORCE_INLINE unsigned T(op_dec)(W65816 *c, unsigned v)
{
    unsigned r = (v - 1u) & MMASK;
    nz(c, r, MSIGN, MMASK);
    return r;
}

CORE_FORCE_INLINE unsigned T(op_tsb)(W65816 *c, unsigned v)
{
    P = (uint8_t)((P & ~FZ) | ((AV & v) ? 0u : FZ));
    return v | AV;
}

CORE_FORCE_INLINE unsigned T(op_trb)(W65816 *c, unsigned v)
{
    P = (uint8_t)((P & ~FZ) | ((AV & v) ? 0u : FZ));
    return v & ~AV & MMASK;
}

/* ---- Accesses at a width -------------------------------------------------------- */

#if W_M8
#  define READ_M(address, next, op)                                       \
    do { uint32_t ea_ = (address); last(c); op(c, rd(c, ea_)); } while (0)
#  define IMM_M(op) do { last(c); op(c, fetch(c)); } while (0)
#  define WRITE_M(address, next, value)                                   \
    do { uint32_t ea_ = (address); last(c); wr(c, ea_, (uint8_t)(value)); } while (0)
#  define RMW_M(address, next, op)                                        \
    do {                                                                  \
        uint32_t ea_ = (address);                                         \
        unsigned v_ = rd(c, ea_);                                         \
        io(c);                                                            \
        v_ = op(c, v_);                                                   \
        last(c);                                                          \
        wr(c, ea_, (uint8_t)v_);                                          \
    } while (0)
#else
#  define READ_M(address, next, op)                                       \
    do {                                                                  \
        uint32_t ea_ = (address);                                         \
        unsigned lo_ = rd(c, ea_);                                        \
        last(c);                                                          \
        op(c, lo_ | (unsigned)rd(c, (ea_ + 1u) & (next)) << 8);           \
    } while (0)
#  define IMM_M(op)                                                       \
    do { unsigned lo_ = fetch(c); last(c); op(c, lo_ | (unsigned)fetch(c) << 8); } while (0)
#  define WRITE_M(address, next, value)                                   \
    do {                                                                  \
        uint32_t ea_ = (address);                                         \
        unsigned v_ = (value);                                            \
        wr(c, ea_, (uint8_t)v_);                                          \
        last(c);                                                          \
        wr(c, (ea_ + 1u) & (next), (uint8_t)(v_ >> 8));                   \
    } while (0)
#  define RMW_M(address, next, op)                                        \
    do {                                                                  \
        uint32_t ea_ = (address);                                         \
        unsigned v_ = rd(c, ea_);                                         \
        v_ |= (unsigned)rd(c, (ea_ + 1u) & (next)) << 8;                  \
        io(c);                                                            \
        v_ = op(c, v_);                                                   \
        wr(c, (ea_ + 1u) & (next), (uint8_t)(v_ >> 8));                   \
        last(c);                                                          \
        wr(c, ea_, (uint8_t)v_);                                          \
    } while (0)
#endif

#if W_X8
#  define READ_X(address, next, op)                                       \
    do { uint32_t ea_ = (address); last(c); op(c, rd(c, ea_)); } while (0)
#  define IMM_X(op) do { last(c); op(c, fetch(c)); } while (0)
#  define WRITE_X(address, next, value)                                   \
    do { uint32_t ea_ = (address); last(c); wr(c, ea_, (uint8_t)(value)); } while (0)
#else
#  define READ_X(address, next, op)                                       \
    do {                                                                  \
        uint32_t ea_ = (address);                                         \
        unsigned lo_ = rd(c, ea_);                                        \
        last(c);                                                          \
        op(c, lo_ | (unsigned)rd(c, (ea_ + 1u) & (next)) << 8);           \
    } while (0)
#  define IMM_X(op)                                                       \
    do { unsigned lo_ = fetch(c); last(c); op(c, lo_ | (unsigned)fetch(c) << 8); } while (0)
#  define WRITE_X(address, next, value)                                   \
    do {                                                                  \
        uint32_t ea_ = (address);                                         \
        unsigned v_ = (value);                                            \
        wr(c, ea_, (uint8_t)v_);                                          \
        last(c);                                                          \
        wr(c, (ea_ + 1u) & (next), (uint8_t)(v_ >> 8));                   \
    } while (0)
#endif

/* ---- Instructions that are not one line ----------------------------------------- */

/* A register pushed at a width: high byte first. */
CORE_FORCE_INLINE void T(push_w)(W65816 *c, unsigned v, unsigned bits)
{
    io(c);
    if (bits == 16u) {
        T(push)(c, (uint8_t)(v >> 8));
    }
    last(c);
    T(push)(c, (uint8_t)v);
}

CORE_FORCE_INLINE unsigned T(pull_w)(W65816 *c, unsigned bits)
{
    unsigned v;
    io(c);
    io(c);
    if (bits == 16u) {
        v = T(pull)(c);
        last(c);
        return v | (unsigned)T(pull)(c) << 8;
    }
    last(c);
    return T(pull)(c);
}

/* A 16-bit value pushed with S's 16 bits (PEA, PEI, PER, PHD). */
CORE_FORCE_INLINE void T(push_new)(W65816 *c, unsigned v)
{
    pushn(c, (uint8_t)(v >> 8));
    last(c);
    pushn(c, (uint8_t)v);
    T(fix_s)(c);
}

CORE_FORCE_INLINE void T(branch)(W65816 *c, bool taken)
{
    int8_t offset;
    uint16_t target;
    if (!taken) {
        last(c);
        fetch(c);
        return;
    }
    offset = (int8_t)fetch(c);
    target = (uint16_t)(PC + offset);
#if W_E
    if ((target ^ PC) & 0xFF00u) {
        io(c);
    }
#endif
    last(c);
    io(c);
    PC = target;
}

/* BRK and COP: the signature byte, PC (and PBR in native mode) and P pushed. */
CORE_FORCE_INLINE void T(software_interrupt)(W65816 *c, uint16_t vector)
{
    unsigned lo;
    fetch(c);
#if !W_E
    T(push)(c, PBR);
#endif
    T(push)(c, (uint8_t)(PC >> 8));
    T(push)(c, (uint8_t)PC);
    T(push)(c, P);
    P = (uint8_t)((P | FI) & ~FD);
    announce(c, vector);
    lo = rd(c, vector);
    last(c);
    PC = (uint16_t)(lo | (unsigned)rd(c, vector + 1u) << 8);
    PBR = 0;
    c->interrupts++;
}

/* NMI or IRQ, polled by the last instruction. */
static void T(interrupt)(W65816 *c)
{
    uint16_t vector;
    unsigned lo;
    rd(c, PB | PC);
    io(c);
    if (c->nmi_at <= c->poll) {
        c->nmi_at = W65816_NEVER;
        update_int_at(c);
        vector = W_E ? W65816_VECTOR_NMI : W65816_VECTOR_NMI_NATIVE;
    } else {
        vector = W_E ? W65816_VECTOR_IRQ : W65816_VECTOR_IRQ_NATIVE;
    }
#if !W_E
    T(push)(c, PBR);
#endif
    T(push)(c, (uint8_t)(PC >> 8));
    T(push)(c, (uint8_t)PC);
#if W_E
    T(push)(c, (uint8_t)(P & ~FX));   /* B clear: not a BRK */
#else
    T(push)(c, P);
#endif
    P = (uint8_t)((P | FI) & ~FD);
    announce(c, vector);
    lo = rd_vector(c, vector);
    last(c);
    PC = (uint16_t)(lo | (unsigned)rd_vector(c, (uint16_t)(vector + 1u)) << 8);
    PBR = 0;
    c->interrupts++;
}

/* MVN (+1) and MVP (-1): a byte moved, the instruction run again until A wraps. */
CORE_FORCE_INLINE void T(block_move)(W65816 *c, int step)
{
    uint8_t source;
    DBR = fetch(c);
    source = fetch(c);
    wr(c, DB | Y, rd(c, (uint32_t)source << 16 | X));
    io(c);
    X = (uint16_t)((X + step) & XMASK);
    Y = (uint16_t)((Y + step) & XMASK);
    last(c);
    io(c);
    if (A-- != 0) {
        PC = (uint16_t)(PC - 3u);
    }
}

/* ---- The opcodes ------------------------------------------------------------------ */

/* A read of A's group in its fifteen modes (STA's: WRITE_ALU_CASES). */
#define ALU_CASES(base, op)                                                    \
    case (base) + 0x01: READ_M(T(am_indx)(c), BANK, op); break;                \
    case (base) + 0x03: READ_M(T(am_sr)(c), ZERO, op); break;                  \
    case (base) + 0x05: READ_M(T(am_dp)(c), ZERO, op); break;                  \
    case (base) + 0x07: READ_M(T(am_indl)(c), BANK, op); break;                \
    case (base) + 0x09: IMM_M(op); break;                                      \
    case (base) + 0x0D: READ_M(T(am_abs)(c), BANK, op); break;                 \
    case (base) + 0x0F: READ_M(T(am_long)(c), BANK, op); break;                \
    case (base) + 0x11: READ_M(T(am_indy_r)(c), BANK, op); break;              \
    case (base) + 0x12: READ_M(T(am_ind)(c), BANK, op); break;                 \
    case (base) + 0x13: READ_M(T(am_sriy)(c), BANK, op); break;                \
    case (base) + 0x15: READ_M(T(am_dpi_x)(c, X), ZERO, op); break;            \
    case (base) + 0x17: READ_M(T(am_indly)(c), BANK, op); break;               \
    case (base) + 0x19: READ_M(T(am_abi_r)(c, Y), BANK, op); break;            \
    case (base) + 0x1D: READ_M(T(am_abi_r)(c, X), BANK, op); break;            \
    case (base) + 0x1F: READ_M(T(am_longx)(c), BANK, op); break;

#define WRITE_ALU_CASES(base, value)                                           \
    case (base) + 0x01: WRITE_M(T(am_indx)(c), BANK, value); break;            \
    case (base) + 0x03: WRITE_M(T(am_sr)(c), ZERO, value); break;              \
    case (base) + 0x05: WRITE_M(T(am_dp)(c), ZERO, value); break;              \
    case (base) + 0x07: WRITE_M(T(am_indl)(c), BANK, value); break;            \
    case (base) + 0x0D: WRITE_M(T(am_abs)(c), BANK, value); break;             \
    case (base) + 0x0F: WRITE_M(T(am_long)(c), BANK, value); break;            \
    case (base) + 0x11: WRITE_M(T(am_indy_w)(c), BANK, value); break;          \
    case (base) + 0x12: WRITE_M(T(am_ind)(c), BANK, value); break;             \
    case (base) + 0x13: WRITE_M(T(am_sriy)(c), BANK, value); break;            \
    case (base) + 0x15: WRITE_M(T(am_dpi_x)(c, X), ZERO, value); break;        \
    case (base) + 0x17: WRITE_M(T(am_indly)(c), BANK, value); break;           \
    case (base) + 0x19: WRITE_M(T(am_abi_w)(c, Y), BANK, value); break;        \
    case (base) + 0x1D: WRITE_M(T(am_abi_w)(c, X), BANK, value); break;        \
    case (base) + 0x1F: WRITE_M(T(am_longx)(c), BANK, value); break;

/* A shift or INC/DEC: dp, A, abs, dp,X, abs,X. */
#define RMW_CASES(base, op)                                                    \
    case (base) + 0x06: RMW_M(T(am_dp)(c), ZERO, op); break;                   \
    case (base) + 0x0E: RMW_M(T(am_abs)(c), BANK, op); break;                  \
    case (base) + 0x16: RMW_M(T(am_dpi_x)(c, X), ZERO, op); break;             \
    case (base) + 0x1E: RMW_M(T(am_abi_w)(c, X), BANK, op); break;

#define ACC_CASE(opcode, op)                                                   \
    case (opcode): io_last(c); SETA(op(c, AV)); break;

#define IMPLIED_CASE(opcode, statement)                                        \
    case (opcode): io_last(c); statement; break;

#define BRANCH_CASE(opcode, condition)                                         \
    case (opcode): T(branch)(c, (condition)); break;

static void T(execute)(W65816 *c, uint8_t op)
{
    switch (op) {
    ALU_CASES(0x00, T(op_ora))
    ALU_CASES(0x20, T(op_and))
    ALU_CASES(0x40, T(op_eor))
    ALU_CASES(0x60, T(op_adc))
    ALU_CASES(0xA0, T(op_lda))
    ALU_CASES(0xC0, T(op_cmp))
    ALU_CASES(0xE0, T(op_sbc))
    WRITE_ALU_CASES(0x80, A)

    RMW_CASES(0x00, T(op_asl))
    RMW_CASES(0x20, T(op_rol))
    RMW_CASES(0x40, T(op_lsr))
    RMW_CASES(0x60, T(op_ror))
    RMW_CASES(0xC0, T(op_dec))
    RMW_CASES(0xE0, T(op_inc))
    ACC_CASE(0x0A, T(op_asl))
    ACC_CASE(0x2A, T(op_rol))
    ACC_CASE(0x4A, T(op_lsr))
    ACC_CASE(0x6A, T(op_ror))
    ACC_CASE(0x1A, T(op_inc))
    ACC_CASE(0x3A, T(op_dec))
    case 0x04: RMW_M(T(am_dp)(c), ZERO, T(op_tsb)); break;
    case 0x0C: RMW_M(T(am_abs)(c), BANK, T(op_tsb)); break;
    case 0x14: RMW_M(T(am_dp)(c), ZERO, T(op_trb)); break;
    case 0x1C: RMW_M(T(am_abs)(c), BANK, T(op_trb)); break;

    case 0x24: READ_M(T(am_dp)(c), ZERO, T(op_bit)); break;
    case 0x2C: READ_M(T(am_abs)(c), BANK, T(op_bit)); break;
    case 0x34: READ_M(T(am_dpi_x)(c, X), ZERO, T(op_bit)); break;
    case 0x3C: READ_M(T(am_abi_r)(c, X), BANK, T(op_bit)); break;
    case 0x89: IMM_M(T(op_bit_imm)); break;

    case 0x64: WRITE_M(T(am_dp)(c), ZERO, 0u); break;               /* STZ */
    case 0x74: WRITE_M(T(am_dpi_x)(c, X), ZERO, 0u); break;
    case 0x9C: WRITE_M(T(am_abs)(c), BANK, 0u); break;
    case 0x9E: WRITE_M(T(am_abi_w)(c, X), BANK, 0u); break;

    case 0xA2: IMM_X(T(op_ldx)); break;
    case 0xA6: READ_X(T(am_dp)(c), ZERO, T(op_ldx)); break;
    case 0xAE: READ_X(T(am_abs)(c), BANK, T(op_ldx)); break;
    case 0xB6: READ_X(T(am_dpi_x)(c, Y), ZERO, T(op_ldx)); break;
    case 0xBE: READ_X(T(am_abi_r)(c, Y), BANK, T(op_ldx)); break;
    case 0xA0: IMM_X(T(op_ldy)); break;
    case 0xA4: READ_X(T(am_dp)(c), ZERO, T(op_ldy)); break;
    case 0xAC: READ_X(T(am_abs)(c), BANK, T(op_ldy)); break;
    case 0xB4: READ_X(T(am_dpi_x)(c, X), ZERO, T(op_ldy)); break;
    case 0xBC: READ_X(T(am_abi_r)(c, X), BANK, T(op_ldy)); break;
    case 0xE0: IMM_X(T(op_cpx)); break;
    case 0xE4: READ_X(T(am_dp)(c), ZERO, T(op_cpx)); break;
    case 0xEC: READ_X(T(am_abs)(c), BANK, T(op_cpx)); break;
    case 0xC0: IMM_X(T(op_cpy)); break;
    case 0xC4: READ_X(T(am_dp)(c), ZERO, T(op_cpy)); break;
    case 0xCC: READ_X(T(am_abs)(c), BANK, T(op_cpy)); break;
    case 0x86: WRITE_X(T(am_dp)(c), ZERO, X); break;
    case 0x8E: WRITE_X(T(am_abs)(c), BANK, X); break;
    case 0x96: WRITE_X(T(am_dpi_x)(c, Y), ZERO, X); break;
    case 0x84: WRITE_X(T(am_dp)(c), ZERO, Y); break;
    case 0x8C: WRITE_X(T(am_abs)(c), BANK, Y); break;
    case 0x94: WRITE_X(T(am_dpi_x)(c, X), ZERO, Y); break;

    BRANCH_CASE(0x10, !(P & FN))
    BRANCH_CASE(0x30, (P & FN) != 0)
    BRANCH_CASE(0x50, !(P & FV))
    BRANCH_CASE(0x70, (P & FV) != 0)
    BRANCH_CASE(0x80, true)
    BRANCH_CASE(0x90, !(P & FC))
    BRANCH_CASE(0xB0, (P & FC) != 0)
    BRANCH_CASE(0xD0, !(P & FZ))
    BRANCH_CASE(0xF0, (P & FZ) != 0)
    case 0x82: {                                                    /* BRL */
        uint16_t offset = T(word)(c);
        last(c);
        io(c);
        PC = (uint16_t)(PC + offset);
        break;
    }

    IMPLIED_CASE(0xEA, (void)0)                                     /* NOP */
    IMPLIED_CASE(0x18, P &= (uint8_t)~FC)
    IMPLIED_CASE(0x38, P |= FC)
    IMPLIED_CASE(0x58, P &= (uint8_t)~FI)
    IMPLIED_CASE(0x78, P |= FI)
    IMPLIED_CASE(0xB8, P &= (uint8_t)~FV)
    IMPLIED_CASE(0xD8, P &= (uint8_t)~FD)
    IMPLIED_CASE(0xF8, P |= FD)
    IMPLIED_CASE(0xAA, T(op_ldx)(c, A))                             /* TAX */
    IMPLIED_CASE(0xA8, T(op_ldy)(c, A))                             /* TAY */
    IMPLIED_CASE(0xBA, T(op_ldx)(c, S))                             /* TSX */
    IMPLIED_CASE(0x9B, T(op_ldy)(c, X))                             /* TXY */
    IMPLIED_CASE(0xBB, T(op_ldx)(c, Y))                             /* TYX */
    IMPLIED_CASE(0x8A, T(op_lda)(c, X))                             /* TXA */
    IMPLIED_CASE(0x98, T(op_lda)(c, Y))                             /* TYA */
#if W_E
    IMPLIED_CASE(0x9A, S = (uint16_t)(0x0100u | (X & 0xFFu)))       /* TXS */
#else
    IMPLIED_CASE(0x9A, S = X)
#endif
    IMPLIED_CASE(0x1B, (S = A, T(fix_s)(c)))                        /* TCS */
    IMPLIED_CASE(0x3B, (A = S, nz(c, A, 0x8000u, 0xFFFFu)))         /* TSC */
    IMPLIED_CASE(0x5B, (D = A, nz(c, D, 0x8000u, 0xFFFFu)))         /* TCD */
    IMPLIED_CASE(0x7B, (A = D, nz(c, A, 0x8000u, 0xFFFFu)))         /* TDC */
    IMPLIED_CASE(0xE8, T(op_ldx)(c, X + 1u))                        /* INX */
    IMPLIED_CASE(0xCA, T(op_ldx)(c, X - 1u))                        /* DEX */
    IMPLIED_CASE(0xC8, T(op_ldy)(c, Y + 1u))                        /* INY */
    IMPLIED_CASE(0x88, T(op_ldy)(c, Y - 1u))                        /* DEY */
    case 0xFB: {                                                    /* XCE */
        bool carry = (P & FC) != 0;
        io_last(c);
        P = (uint8_t)((P & ~FC) | (c->r.e ? FC : 0u));
        c->r.e = carry;
        if (carry) {
            set_p(c, P | FM | FX);
            S = (uint16_t)(0x0100u | (S & 0xFFu));
        }
        break;
    }
    case 0xEB:                                                      /* XBA */
        io(c);
        last(c);
        io(c);
        A = (uint16_t)(A >> 8 | A << 8);
        nz(c, A, 0x80u, 0xFFu);
        break;
    case 0xC2: {                                                    /* REP */
        unsigned v = fetch(c);
        last(c);
        io(c);
        set_p(c, P & ~v);
        break;
    }
    case 0xE2: {                                                    /* SEP */
        unsigned v = fetch(c);
        last(c);
        io(c);
        set_p(c, P | v);
        break;
    }

    case 0x48: T(push_w)(c, A, MBITS); break;                       /* PHA */
    case 0xDA: T(push_w)(c, X, XBITS); break;                       /* PHX */
    case 0x5A: T(push_w)(c, Y, XBITS); break;                       /* PHY */
    case 0x08: T(push_w)(c, P, 8u); break;                          /* PHP */
    case 0x8B: T(push_w)(c, DBR, 8u); break;                        /* PHB */
    case 0x4B: T(push_w)(c, PBR, 8u); break;                        /* PHK */
    case 0x68: T(op_lda)(c, T(pull_w)(c, MBITS)); break;            /* PLA */
    case 0xFA: T(op_ldx)(c, T(pull_w)(c, XBITS)); break;            /* PLX */
    case 0x7A: T(op_ldy)(c, T(pull_w)(c, XBITS)); break;            /* PLY */
    case 0x28: set_p(c, T(pull_w)(c, 8u)); break;                   /* PLP */
    case 0x0B: io(c); T(push_new)(c, D); break;                     /* PHD */
    case 0x2B: {                                                    /* PLD */
        unsigned lo;
        io(c);
        io(c);
        lo = pulln(c);
        last(c);
        D = (uint16_t)(lo | (unsigned)pulln(c) << 8);
        T(fix_s)(c);
        nz(c, D, 0x8000u, 0xFFFFu);
        break;
    }
    case 0xAB:                                                      /* PLB */
        io(c);
        io(c);
        last(c);
        DBR = pulln(c);
        T(fix_s)(c);
        nz(c, DBR, 0x80u, 0xFFu);
        break;
    case 0xF4: T(push_new)(c, T(word)(c)); break;                   /* PEA */
    case 0xD4: {                                                    /* PEI */
        unsigned u = fetch(c), lo;
        T(dp_cycle)(c);
        lo = rd(c, (uint16_t)(D + u));
        T(push_new)(c, lo | (unsigned)rd(c, (uint16_t)(D + u + 1u)) << 8);
        break;
    }
    case 0x62: {                                                    /* PER */
        uint16_t offset = T(word)(c);
        io(c);
        T(push_new)(c, (uint16_t)(PC + offset));
        break;
    }

    case 0x4C: {                                                    /* JMP abs */
        unsigned lo = fetch(c);
        last(c);
        PC = (uint16_t)(lo | (unsigned)fetch(c) << 8);
        break;
    }
    case 0x5C: {                                                    /* JML long */
        uint16_t target = T(word)(c);
        last(c);
        PBR = fetch(c);
        PC = target;
        break;
    }
    case 0x6C: {                                                    /* JMP (abs) */
        uint16_t pointer = T(word)(c);
        unsigned lo = rd(c, pointer);
        last(c);
        PC = (uint16_t)(lo | (unsigned)rd(c, (uint16_t)(pointer + 1u)) << 8);
        break;
    }
    case 0x7C: {                                                    /* JMP (abs,X) */
        uint16_t pointer = (uint16_t)(T(word)(c) + X);
        unsigned lo;
        io(c);
        lo = rd(c, PB | pointer);
        last(c);
        PC = (uint16_t)(lo | (unsigned)rd(c, PB | (uint16_t)(pointer + 1u)) << 8);
        break;
    }
    case 0xDC: {                                                    /* JML [abs] */
        uint16_t pointer = T(word)(c);
        unsigned lo = rd(c, pointer);
        lo |= (unsigned)rd(c, (uint16_t)(pointer + 1u)) << 8;
        last(c);
        PBR = rd(c, (uint16_t)(pointer + 2u));
        PC = (uint16_t)lo;
        break;
    }
    case 0x20: {                                                    /* JSR abs */
        uint16_t target = T(word)(c);
        io(c);
        PC--;
        T(push)(c, (uint8_t)(PC >> 8));
        last(c);
        T(push)(c, (uint8_t)PC);
        PC = target;
        break;
    }
    case 0x22: {                                                    /* JSL long */
        uint16_t target = T(word)(c);
        uint8_t bank;
        pushn(c, PBR);
        io(c);
        bank = fetch(c);
        PC--;
        pushn(c, (uint8_t)(PC >> 8));
        last(c);
        pushn(c, (uint8_t)PC);
        T(fix_s)(c);
        PBR = bank;
        PC = target;
        break;
    }
    case 0xFC: {                                                    /* JSR (abs,X) */
        unsigned lo = fetch(c), target;
        uint16_t pointer;
        pushn(c, (uint8_t)(PC >> 8));
        pushn(c, (uint8_t)PC);
        pointer = (uint16_t)((lo | (unsigned)fetch(c) << 8) + X);
        io(c);
        target = rd(c, PB | pointer);
        last(c);
        PC = (uint16_t)(target | (unsigned)rd(c, PB | (uint16_t)(pointer + 1u)) << 8);
        T(fix_s)(c);
        break;
    }
    case 0x60: {                                                    /* RTS */
        unsigned lo;
        io(c);
        io(c);
        lo = T(pull)(c);
        lo |= (unsigned)T(pull)(c) << 8;
        last(c);
        io(c);
        PC = (uint16_t)(lo + 1u);
        break;
    }
    case 0x6B: {                                                    /* RTL */
        unsigned lo;
        io(c);
        io(c);
        lo = pulln(c);
        lo |= (unsigned)pulln(c) << 8;
        last(c);
        PBR = pulln(c);
        PC = (uint16_t)(lo + 1u);
        T(fix_s)(c);
        break;
    }
    case 0x40: {                                                    /* RTI */
        unsigned lo;
        io(c);
        io(c);
        set_p(c, T(pull)(c));
        lo = T(pull)(c);
#if W_E
        last(c);
        PC = (uint16_t)(lo | (unsigned)T(pull)(c) << 8);
#else
        lo |= (unsigned)T(pull)(c) << 8;
        last(c);
        PBR = T(pull)(c);
        PC = (uint16_t)lo;
#endif
        break;
    }
    case 0x00:                                                      /* BRK */
        T(software_interrupt)(c, W_E ? W65816_VECTOR_IRQ : W65816_VECTOR_BRK_NATIVE);
        break;
    case 0x02:                                                      /* COP */
        T(software_interrupt)(c, W_E ? W65816_VECTOR_COP : W65816_VECTOR_COP_NATIVE);
        break;
    case 0x42: last(c); io(c); PC++; break;                         /* WDM: its byte not read */
    case 0x54: T(block_move)(c, 1); break;                          /* MVN */
    case 0x44: T(block_move)(c, -1); break;                         /* MVP */
    case 0xCB: io(c); last(c); io(c); c->waiting = true; break;     /* WAI */
    case 0xDB: io(c); last(c); io(c); c->stopped = true; break;     /* STP */

    default:
        CORE_ASSERT(!"every opcode has a case");
        break;
    }
}

#undef T
#undef MBITS
#undef XBITS
#undef MMASK
#undef MSIGN
#undef XMASK
#undef XSIGN
#undef AV
#undef SETA
#undef READ_M
#undef IMM_M
#undef WRITE_M
#undef RMW_M
#undef READ_X
#undef IMM_X
#undef WRITE_X
#undef ALU_CASES
#undef WRITE_ALU_CASES
#undef RMW_CASES
#undef ACC_CASE
#undef IMPLIED_CASE
#undef BRANCH_CASE
