/*
 * emu/x86/x86_model.h - The CPU models, as data (07 §2): what differs
 * between the 386 DX and the 486 DX beyond the opcode map (whose entries
 * say which model brought them and what each model takes).
 *
 * A model is not a renamed 386 (spec §9.1): the 486 DX writes EFLAGS.AC
 * (and ID: it is a stepping with CPUID), has CR0's NE, WP, AM, NW and CD,
 * its 387 inside (ET always set), a 32-byte prefetch queue, test registers
 * TR3-TR7 and its own cycle counts (Intel486 Programmer's Reference Manual,
 * hits in the cache; A-02: per instruction, not bus exact).
 *
 * Thread-safety: constant data.
 */
#ifndef EMU_X86_X86_MODEL_H
#define EMU_X86_X86_MODEL_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef enum X86Model {
    X86_MODEL_386DX,
    X86_MODEL_486DX,
    X86_MODEL_COUNT
} X86Model;

/* What protected mode and task switches cost beyond the real-mode form
 * of the same instruction (the opcode map holds that), and the entry of a
 * hardware interrupt in real mode. */
typedef struct X86ModelCosts {
    uint16_t load_segment;      /* MOV/POP sreg, LDS... in protected mode */
    uint16_t jump, jump_gate;   /* far JMP, through a call gate */
    uint16_t call, call_gate, call_inner;   /* far CALL, gate, to an inner level */
    uint16_t return_, return_outer;         /* RETF, to an outer level */
    uint16_t interrupt, interrupt_inner, interrupt_v86;
    uint16_t iret, iret_outer, iret_v86;
    uint16_t task_switch;
    uint16_t hardware_interrupt;   /* real mode, the whole entry */
    uint8_t  taken;             /* a jump taken over one not taken */
} X86ModelCosts;

typedef struct X86ModelInfo {
    const char   *id;           /* as options name it: "386", "486" */
    const char   *name;
    uint32_t      flags;        /* EFLAGS bits beyond the 386's that software writes */
    uint32_t      cr0_writable; /* CR0 bits MOV CR0 changes */
    uint32_t      cr0_fixed;    /* CR0 bits always set */
    uint8_t       queue_size;   /* prefetch queue */
    uint8_t       first_test_register;
    bool          fpu_inside;   /* its 387 is part of it */
    uint32_t      reset_edx;    /* EDX after reset: family, model, stepping */
    uint32_t      cpuid_signature;   /* CPUID: when software can change EFLAGS.ID */
    uint32_t      cpuid_features;
    X86ModelCosts costs;
} X86ModelInfo;

const X86ModelInfo *x86_model_info(X86Model model);

/* The model `id` names ("386", "486"); false if none. */
bool x86_model_parse(const char *id, X86Model *model);

CORE_EXTERN_C_END

#endif /* EMU_X86_X86_MODEL_H */
