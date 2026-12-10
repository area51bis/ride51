/*
 * m6502isa/m6502isa_internal.h - The tables the library's files share: each
 * operation's flow and effects, each opcode's operation, mode and cycles.
 */
#ifndef M6502ISA_M6502ISA_INTERNAL_H
#define M6502ISA_M6502ISA_INTERNAL_H

#include "m6502isa/m6502isa.h"

/* What an operation does with its operand in memory. */
typedef enum M6502IsaAccess {
    M6502ISA_ACCESS_NONE,
    M6502ISA_ACCESS_READ,
    M6502ISA_ACCESS_WRITE,
    M6502ISA_ACCESS_RMW      /* in mode ACC: A read and written */
} M6502IsaAccess;

typedef struct M6502IsaOpInfo {
    const char *name;
    uint8_t     flow;            /* M6502IsaFlow */
    uint8_t     access;          /* M6502IsaAccess of its operand */
    uint8_t     reads, writes;   /* M6502ISA_UNIT_*, its mode's index besides */
    uint8_t     flags_read, flags_written;
    uint8_t     memory;          /* M6502ISA_MEM_* of the stack and vectors */
} M6502IsaOpInfo;

typedef struct M6502IsaOpcode {
    uint8_t op;                  /* M6502IsaOp */
    uint8_t mode;                /* M6502IsaMode */
    uint8_t cycles, cycles_max;
    uint8_t documented;
} M6502IsaOpcode;

typedef struct M6502IsaModeInfo {
    uint8_t operand_size;        /* bytes after the opcode */
    uint8_t index;               /* M6502ISA_UNIT_X or _Y if indexed, else 0 */
    uint8_t memory;              /* the operand is an address of data */
} M6502IsaModeInfo;

extern const M6502IsaOpInfo m6502isa_ops[M6502ISA_OP_COUNT];
extern const M6502IsaModeInfo m6502isa_modes[M6502ISA_MODE_COUNT];
extern const M6502IsaOpcode m6502isa_opcodes[256];

#endif /* M6502ISA_M6502ISA_INTERNAL_H */
