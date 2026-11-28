/*
 * z80isa/z80isa_internal.h - What each operation is, shared by the files of
 * z80isa: its name, its flow and its effects besides its operands'.
 */
#ifndef Z80ISA_Z80ISA_INTERNAL_H
#define Z80ISA_Z80ISA_INTERNAL_H

#include "z80isa/z80isa.h"

/* What an operand's slot does: read, written, or both. */
#define Z80ISA_ROLE_R  1u
#define Z80ISA_ROLE_W  2u
#define Z80ISA_ROLE_RW 3u
#define Z80ISA_ROLES(first, second) ((uint8_t)((first) | ((second) << 2)))

typedef struct Z80IsaOpInfo {
    const char *name;
    uint8_t     flow;            /* Z80IsaFlow */
    uint8_t     roles;           /* Z80ISA_ROLES of arg[0] and arg[1] */
    uint32_t    reads, writes;   /* units besides the operands' */
    uint8_t     flags_read, flags_written;
    uint8_t     access;          /* Z80ISA_MEM_* / Z80ISA_IO_* besides the operands' */
} Z80IsaOpInfo;

extern const Z80IsaOpInfo z80isa_ops[Z80ISA_OP_COUNT];

#endif /* Z80ISA_Z80ISA_INTERNAL_H */
