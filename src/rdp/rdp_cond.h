/*
 * rdp/rdp_cond.h - Conditions of breakpoints, run inside the emulator
 * (08 §3: whatever happens per stop happens there; the debugger compiles
 * its expression, with its symbols resolved, into a program of these).
 *
 * A program is bytes: an opcode, then its operands (little-endian), on a
 * stack of signed 64-bit numbers. An address is one number: the segment in
 * its high 32 bits, the offset in its low 32 bits (LOAD splits it).
 *   CONST  i64            push it
 *   REG    u8 reg, u8 bit, u8 width   push bits [bit, bit + width) of the register
 *   LOAD   u8 space, u8 size, u8 flags    pop an address, push the `size` bytes there
 *          (flags: RDP_LOAD_SIGNED sign-extends, RDP_LOAD_BIG reads them big-endian:
 *          the 68000's order)
 *   DUP, SWAP, DROP
 *   SEXT   u8 bits        sign-extend the top from `bits` bits
 *   ZEXT   u8 bits        keep its low `bits` bits
 *   NEG, NOT (logical), BNOT (bitwise)
 *   ADD, SUB, MUL, DIV, MOD, UDIV, UMOD, SHL, SHR (arithmetic), USHR, AND, OR, XOR,
 *   EQ, NE, LT, LE, GT, GE, ULT, ULE, UGT, UGE, LAND, LOR   pop b, pop a, push a op b
 * The condition holds when the program ends with a number other than 0 on
 * top. It cannot be evaluated (a read the target refuses, a division by
 * zero, a stack too short or too deep, an unknown opcode): the breakpoint
 * stops, and says so.
 *
 * A trace (a tracepoint's message, 08 §4) is what is captured each time
 * the tracepoint is met, for the debugger to show (it knows their types):
 *   u8 count, then each: u8 kind (RdpCapture), u16 size, a program as a
 *   condition's of `size` bytes, and for BYTES: u8 space, u16 length
 * VALUE takes the number its program leaves, BYTES the `length` bytes at
 * the address it leaves. What was captured: for each, u8 ok, then VALUE's
 * 8 bytes (the number, little-endian) or BYTES' `length` (zeros when not
 * ok: a read the target refused...).
 *
 * Thread-safety: none (on the emulation thread, between runs).
 */
#ifndef RDP_RDP_COND_H
#define RDP_RDP_COND_H

#include "core/array.h"
#include "rdp/rdp.h"

CORE_EXTERN_C_BEGIN

typedef enum RdpOp {
    RDP_OP_CONST = 1, RDP_OP_REG, RDP_OP_LOAD, RDP_OP_DUP, RDP_OP_SWAP, RDP_OP_DROP,
    RDP_OP_SEXT, RDP_OP_ZEXT, RDP_OP_NEG, RDP_OP_NOT, RDP_OP_BNOT,
    RDP_OP_ADD, RDP_OP_SUB, RDP_OP_MUL, RDP_OP_DIV, RDP_OP_MOD, RDP_OP_UDIV, RDP_OP_UMOD,
    RDP_OP_SHL, RDP_OP_SHR, RDP_OP_USHR, RDP_OP_AND, RDP_OP_OR, RDP_OP_XOR,
    RDP_OP_EQ, RDP_OP_NE, RDP_OP_LT, RDP_OP_LE, RDP_OP_GT, RDP_OP_GE,
    RDP_OP_ULT, RDP_OP_ULE, RDP_OP_UGT, RDP_OP_UGE, RDP_OP_LAND, RDP_OP_LOR,
    RDP_OP_COUNT
} RdpOp;

/* LOAD's flags. */
enum { RDP_LOAD_SIGNED = 1, RDP_LOAD_BIG = 2 };

#define RDP_COND_STACK 32u

typedef enum RdpCapture {
    RDP_CAPTURE_VALUE,
    RDP_CAPTURE_BYTES
} RdpCapture;

#define RDP_CAPTURE_MAX 1024u   /* BYTES' length at most */

/* Runs `code` on `target` (its registers and memory as they are): true and *holds when it
 * could be evaluated. */
bool rdp_condition_eval(const uint8_t *code, size_t size, const RdpTarget *target, bool *holds);

/* Appends to `out` (of uint8_t) what `trace` captures on `target`; false (nothing appended)
 * when it is malformed. */
bool rdp_trace_capture(const uint8_t *trace, size_t size, const RdpTarget *target,
                       CoreArray *out);

CORE_EXTERN_C_END

#endif /* RDP_RDP_COND_H */
