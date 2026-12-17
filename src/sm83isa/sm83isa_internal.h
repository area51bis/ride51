/*
 * sm83isa/sm83isa_internal.h - What each operation is, shared by the files of sm83isa: its
 * name, its flow and its effects besides its operands'.
 */
#ifndef SM83ISA_SM83ISA_INTERNAL_H
#define SM83ISA_SM83ISA_INTERNAL_H

#include "sm83isa/sm83isa.h"

/* What an operand's slot does: read, written, or both. */
#define SM83ISA_ROLE_R  1u
#define SM83ISA_ROLE_W  2u
#define SM83ISA_ROLE_RW 3u
#define SM83ISA_ROLES(first, second) ((uint8_t)((first) | ((second) << 2)))

typedef struct Sm83IsaOpInfo {
    const char *name;
    uint8_t     flow;            /* Sm83IsaFlow */
    uint8_t     roles;           /* SM83ISA_ROLES of arg[0] and arg[1] */
    uint16_t    reads, writes;   /* units besides the operands' */
    uint8_t     flags_read, flags_written;
    uint8_t     access;          /* SM83ISA_MEM_* besides the operands' (the stack) */
} Sm83IsaOpInfo;

extern const Sm83IsaOpInfo sm83isa_ops[SM83ISA_OP_COUNT];

#endif /* SM83ISA_SM83ISA_INTERNAL_H */
