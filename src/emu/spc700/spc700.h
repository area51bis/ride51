/*
 * emu/spc700/spc700.h - The Sony SPC700's CPU core (20 §6, D-138).
 *
 * An interpreter of the SPC700, the S-SMP's CPU in the SNES's APU: every
 * opcode with its cycles and its bus accesses in their order (the dummy
 * reads of PC and of a written address too), SLEEP and STOP.
 *
 * A cycle is an access (a read or a write at a 16-bit address) or an
 * internal one. Memory is the owner's 64 KB `ram`: an access there lasts
 * `ram_cycle` units of `t`, an internal cycle `idle_cycle`. Pages (256
 * bytes) may be trapped, wholly or in part (the S-SMP's registers at
 * 00F0h-00FFh, its IPL ROM at FFC0h-FFFFh): their accesses go to
 * Spc700Bus, which adds their length to `t` itself.
 *
 * The SPC700 has no interrupts wired on the SNES: none are modelled.
 *
 * The Spc700 struct is public so a board embeds it and its callbacks reach
 * `t` and the registers directly; it must not be copied after
 * spc700_init. `t` counts from the run's start as the owner sets it (it
 * resets it between runs, keeping its own absolute time).
 *
 * Thread-safety: none; a CPU runs on its machine's emulation thread.
 */
#ifndef EMU_SPC700_SPC700_H
#define EMU_SPC700_SPC700_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define SPC700_FLAG_C 0x01u
#define SPC700_FLAG_Z 0x02u
#define SPC700_FLAG_I 0x04u
#define SPC700_FLAG_H 0x08u
#define SPC700_FLAG_B 0x10u
#define SPC700_FLAG_P 0x20u   /* the direct page at 0100h */
#define SPC700_FLAG_V 0x40u
#define SPC700_FLAG_N 0x80u

/* What a page's accesses do (trap_read, trap_write). */
enum {
    SPC700_TRAP_NONE,   /* the RAM */
    SPC700_TRAP_PAGE,   /* the bus */
    SPC700_TRAP_IO,     /* the bus at xxF0h-xxFFh, the RAM below */
    SPC700_TRAP_ROM     /* the bus at xxC0h-xxFFh, the RAM below */
};

typedef struct Spc700Regs {
    uint8_t  a, x, y, sp, psw;
    uint16_t pc;
} Spc700Regs;

typedef struct Spc700 Spc700;

/* The board around the CPU, for the trapped addresses: each adds its
 * access's length to `t` (at the cycle's start when called). */
typedef struct Spc700Bus {
    void *user;
    uint8_t (*read)(void *user, Spc700 *c, uint16_t address);
    void    (*write)(void *user, Spc700 *c, uint16_t address, uint8_t value);
} Spc700Bus;

struct Spc700 {
    Spc700Regs r;
    uint32_t   t;            /* the owner's units; it sets it between runs */
    uint32_t   limit;        /* the current run ends when t reaches it */
    uint32_t   ram_cycle;    /* an access to the RAM's length (1 after spc700_init) */
    uint32_t   idle_cycle;   /* an internal cycle's length (1 after spc700_init) */
    uint8_t   *ram;          /* 64 KB, the owner's */
    uint8_t    trap_read[256];    /* SPC700_TRAP_* a page */
    uint8_t    trap_write[256];
    bool       sleeping;     /* SLEEP: forever (nothing wakes it on the SNES) */
    bool       stopped;      /* STOP: until a reset */
    Spc700Bus  bus;
};

/* Clears the CPU (registers 0, SP EFh, PSW 02h; PC 0 until spc700_reset),
 * takes the bus (copied) and the RAM; nothing trapped, every cycle 1
 * long. */
void spc700_init(Spc700 *c, const Spc700Bus *bus, uint8_t *ram);

/* A reset: PC from FFFEh (read through the bus as an instruction would
 * be, without time), SLEEP and STOP ended; the other registers as they
 * were (the IPL sets them). */
void spc700_reset(Spc700 *c);

/* Runs instructions while `t` < `limit` (the last one may end past it);
 * asleep or stopped it reads PC and idles, a cycle pair at a time. */
void spc700_run(Spc700 *c, uint32_t limit);

CORE_EXTERN_C_END

#endif /* EMU_SPC700_SPC700_H */
