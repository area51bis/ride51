/*
 * emu/x86/x86_model.c - The CPU models (see x86_model.h).
 *
 * The 386's costs are those the core has charged since its first step
 * (Intel 386 DX reference); the 486's come from the Intel486 Programmer's
 * Reference Manual (each cost here is the protected-mode form minus the
 * real-mode one the opcode map charges). The 486 DX is a stepping with
 * CPUID (family 4, model 1: a DX), its 387 inside (feature bit 0, FPU).
 */
#include "emu/x86/x86_model.h"

#include "emu/x86/x86_cpu.h"

#include "core/assert.h"

#include <string.h>

static const X86ModelInfo MODELS[X86_MODEL_COUNT] = {
    { "386", "386DX", 0, ~(X86_CR0_NE | X86_CR0_WP | X86_CR0_AM | X86_CR0_NW | X86_CR0_CD),
      0, 16, 6, false, 0x0308, 0, 0,
      /* MOV sreg 18 (2), JMP ptr 27 (12), gate 45, CALL ptr 34 (17), gate 52,
       * inner 86, RETF 32 (18), outer 68, INT 59 (37), inner 99, V86 119,
       * IRET 38 (22), outer 82, to V86 60, a task switch ~300 */
      { 16, 15, 33, 17, 35, 69, 14, 50, 22, 62, 82, 16, 60, 38, 290, 59, 4 } },
    { "486", "486DX", X86_FLAG_AC | X86_FLAG_ID,
      X86_CR0_PE | X86_CR0_MP | X86_CR0_EM | X86_CR0_TS | X86_CR0_NE | X86_CR0_WP |
          X86_CR0_AM | X86_CR0_NW | X86_CR0_CD | X86_CR0_PG,
      X86_CR0_ET, 32, 3, true, 0x0415, 0x0415, 0x00000001u,
      /* MOV sreg 9 (3), JMP ptr 18 (17), gate 20, CALL ptr 20 (18), gate 35,
       * inner 69, RETF 18 (13), outer 33, INT 44 (30), inner 71, V86 82,
       * IRET 20 (15), outer 36, to V86 36, a task switch ~170 */
      { 6, 1, 3, 2, 17, 51, 5, 20, 14, 41, 52, 5, 21, 21, 162, 26, 2 } },
};

const X86ModelInfo *x86_model_info(X86Model model)
{
    CORE_ASSERT((unsigned)model < X86_MODEL_COUNT);
    return &MODELS[model];
}

bool x86_model_parse(const char *id, X86Model *model)
{
    unsigned i;
    for (i = 0; i < X86_MODEL_COUNT; i++) {
        if (strcmp(id, MODELS[i].id) == 0) {
            *model = (X86Model)i;
            return true;
        }
    }
    return false;
}
