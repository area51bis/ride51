/*
 * emu/upd7725/upd7725.h - NEC's µPD7725 and µPD96050 signal processors
 * (20 §9, D-138).
 *
 * An interpreter of the µPD77C25's instruction set, the two chips as
 * revisions (data: the program counter's, ROM pointer's and data
 * pointer's widths): the µPD7725 (DSP-1 to DSP-4: 2048 words of program,
 * 1024 of data ROM, 256 of RAM) and the µPD96050 (ST010, ST011: 16384,
 * 2048, 2048). Each instruction is one cycle: the ALU and the move of
 * OP and RT, the jumps, LD; the 16 x 16 multiplier's product (K x L)
 * after each, as the chip's M and N.
 *
 * The host (on the SNES, the 65816) talks to it through DR, 8 or 16 bits
 * at a time by SR's DRC, RQM telling either side whose turn it is, and
 * (the µPD96050) through its data RAM. The serial ports and their
 * acknowledges are not wired on the boards: SIACK and SOACK read 0.
 *
 * The data RAM is little-endian bytes (the host's view, and the
 * battery's on ST010's boards), `ram` the owner's or the chip's own.
 *
 * A wait for the host (a JRQM or JNRQM to itself while it holds) is
 * passed at once: nothing but the host changes RQM.
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_UPD7725_UPD7725_H
#define EMU_UPD7725_UPD7725_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef enum Upd7725Revision {
    UPD7725_REV_7725,
    UPD7725_REV_96050
} Upd7725Revision;

#define UPD7725_PROGRAM_MAX 16384u   /* words */
#define UPD7725_DATA_MAX    2048u
#define UPD7725_RAM_BYTES   4096u    /* the µPD96050's 2048 words */

/* The flags of each accumulator's ALU. */
#define UPD7725_OV0 0x01u
#define UPD7725_OV1 0x02u
#define UPD7725_Z   0x04u
#define UPD7725_C   0x08u
#define UPD7725_S0  0x10u
#define UPD7725_S1  0x20u

/* SR's bits. */
#define UPD7725_SR_P0   0x0001u
#define UPD7725_SR_P1   0x0002u
#define UPD7725_SR_EI   0x0080u
#define UPD7725_SR_SIC  0x0100u
#define UPD7725_SR_SOC  0x0200u
#define UPD7725_SR_DRC  0x0400u   /* DR 8 bits */
#define UPD7725_SR_DMA  0x0800u
#define UPD7725_SR_DRS  0x1000u   /* DR's first byte done */
#define UPD7725_SR_USF0 0x2000u
#define UPD7725_SR_USF1 0x4000u
#define UPD7725_SR_RQM  0x8000u   /* the host's turn */

typedef struct Upd7725Model {
    const char *name;
    unsigned    pc_mask, rp_mask, dp_mask;
    unsigned    program_words, data_words, ram_bytes;
} Upd7725Model;

extern const Upd7725Model upd7725_models[2];

/* The registers, an index each: OP's and LD's plain sources and destinations reach them
 * by it. A, B, K and L are signed (int16_t as read). */
enum {
    UPD7725_TRB, UPD7725_A, UPD7725_B, UPD7725_TR, UPD7725_DP, UPD7725_RP, UPD7725_DR,
    UPD7725_SR, UPD7725_SO, UPD7725_SI, UPD7725_K, UPD7725_L,
    UPD7725_NONE,   /* what a move to nothing writes */
    UPD7725_REGS
};

/* An instruction decoded once, when the program is loaded. */
typedef struct Upd7725Op {
    uint8_t  type;        /* OP, RT, JP, LD (bits 22-23) */
    uint8_t  src, dst;    /* a register's index, or one of upd7725.c's special moves */
    uint8_t  alu;         /* 0: none */
    uint8_t  psel, asl;
    uint8_t  dp_add, dp_low, dphm;   /* DP's change (none when the move writes DP): */
    uint16_t dp_high;                /* ((DP & high) | ((DP + add) & low)) ^ DPHM */
    uint8_t  rpdcr;       /* RP's decrement, 0 or 1 (none when the move writes RP) */
    uint16_t brch;        /* JP's condition */
    uint16_t value;       /* LD's immediate; JP's address (bank and NA) */
} Upd7725Op;

typedef struct Upd7725 {
    const Upd7725Model *model;
    unsigned  pc_mask, rp_mask, dp_mask, ram_mask;   /* the model's, at hand */
    Upd7725Op program[UPD7725_PROGRAM_MAX];
    uint16_t  data[UPD7725_DATA_MAX];
    uint8_t  *ram;                            /* model->ram_bytes */
    uint8_t   own_ram[UPD7725_RAM_BYTES];
    uint16_t  stack[16];
    unsigned  pc, sp;
    uint16_t  r[UPD7725_REGS];
    unsigned  flags[2];                       /* A's, B's */
} Upd7725;

/* The model's sizes, its own RAM, everything cleared (upd7725_reset). */
void upd7725_init(Upd7725 *c, Upd7725Revision revision);

/* The firmware as its dumps keep it: the program's words (3 bytes each,
 * little-endian), then the data ROM's (2 each). `size` must be the
 * model's: (program_words * 3 + data_words * 2). */
void upd7725_load(Upd7725 *c, const uint8_t *firmware);
size_t upd7725_firmware_size(const Upd7725Model *model);

/* One word of the program (24 bits) at `address`, decoded. */
void upd7725_set_word(Upd7725 *c, unsigned address, uint32_t word);

/* The data RAM elsewhere (model->ram_bytes): the board's battery-backed one. */
void upd7725_set_ram(Upd7725 *c, uint8_t *ram);

/* /RESET: the registers cleared (the RAM kept). */
void upd7725_reset(Upd7725 *c);

/* `cycles` instructions. */
void upd7725_run(Upd7725 *c, uint64_t cycles);

/* The host's side. */
uint8_t upd7725_read_sr(const Upd7725 *c);
uint8_t upd7725_read_dr(Upd7725 *c);
void    upd7725_write_dr(Upd7725 *c, uint8_t value);
uint8_t upd7725_read_ram(const Upd7725 *c, unsigned address);
void    upd7725_write_ram(Upd7725 *c, unsigned address, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_UPD7725_UPD7725_H */
