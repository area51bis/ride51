/*
 * emu/arm/arm.h - An ARM60 (ARMv3) in ARM mode (20 §9, D-138).
 *
 * The ST018's processor as ares runs it: the ARM instruction set of
 * ARMv3 in its 32-bit modes (data processing with the barrel shifter, MRS
 * and MSR, MUL and MLA, single and block transfers, SWP, branches, SWI;
 * the coprocessor instructions and the rest undefined), the banked
 * registers of each mode, its three-stage pipeline as the program counter
 * 8 bytes ahead and a reload of two fetches after a jump.
 *
 * Time `t` counts its clocks: a bus access 1 (the instruction's fetch
 * too), an internal cycle 1 (a shift by a register, a load's last, a
 * multiplier's steps).
 *
 * The bus: eight 512 MB regions (the address's top 3 bits), each either
 * memory given as a pointer and a mask (read-only or writable) or the
 * owner's functions.
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_ARM_ARM_H
#define EMU_ARM_ARM_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* The modes (CPSR's low 5 bits). */
enum {
    ARM_USR = 0x10, ARM_FIQ = 0x11, ARM_IRQ = 0x12, ARM_SVC = 0x13, ARM_ABT = 0x17,
    ARM_UND = 0x1B, ARM_SYS = 0x1F
};

/* A region of the bus: memory (`data` and `mask`), or the owner's functions when NULL. */
typedef struct ArmRegion {
    uint8_t *data;
    uint32_t mask;
    bool     writable;
} ArmRegion;

typedef struct ArmBus {
    void    *user;
    /* the regions without memory: a byte (`size` 1) or a word (4, the address aligned) */
    uint32_t (*read)(void *user, uint32_t address, unsigned size);
    void     (*write)(void *user, uint32_t address, uint32_t value, unsigned size);
} ArmBus;

/* The banked registers: R8-R14 of FIQ and of the rest, R13-R14 of each other mode. */
enum { ARM_BANK_USR, ARM_BANK_FIQ, ARM_BANK_IRQ, ARM_BANK_SVC, ARM_BANK_ABT, ARM_BANK_UND,
       ARM_BANK_NONE, ARM_BANKS };

typedef struct Arm {
    uint32_t r[16];          /* the current mode's view; R15 the fetch's address */
    bool     n, z, c, v;
    bool     i, f;
    unsigned mode;
    uint32_t spsr[ARM_BANKS];
    uint32_t bank[ARM_BANKS][7];   /* R8-R14 (R8-R12 kept by USR's and FIQ's only) */
    bool     reload;
    uint64_t t;
    ArmRegion region[8];
    ArmBus   bus;
} Arm;

void arm_init(Arm *a, const ArmBus *bus);

/* Region `index` (the address's bits 29-31) as memory; `data` NULL gives it to the bus. */
void arm_set_region(Arm *a, unsigned index, uint8_t *data, uint32_t mask, bool writable);

/* Power on or reset: SVC, IRQs and FIQs masked, from address 0; the registers cleared. */
void arm_reset(Arm *a);

/* Run until clock `limit`. */
void arm_run(Arm *a, uint64_t limit);

/* CPSR as a word. */
uint32_t arm_cpsr(const Arm *a);

/* The word at `address` without effects on the bus's functions' side (0 there). */
uint32_t arm_peek(const Arm *a, uint32_t address);

CORE_EXTERN_C_END

#endif /* EMU_ARM_ARM_H */
