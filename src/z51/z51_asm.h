/*
 * z51/z51_asm.h - The Z80 assembler of Z51 (14 §A, 06 §5).
 *
 * The compiler's own assembler, also for asm { } blocks and assembler files
 * in a program; usable on its own. Built on the instruction set's data
 * (z80isa): instructions are encoded by z80isa, so
 * the assembler and the disassembler cannot disagree.
 *
 * The syntax is SjASMPlus's for what it covers: every Z80 instruction (the
 * undocumented IXH/IXL/IYH/IYL, also XH/XL/HX/LX/YH/YL/HY/LY, SLL/SLI,
 * IN (C), OUT (C),0, and the DDCB forms that copy to a register written
 * either way: "rlc (ix+5),b" or "ld b,rlc (ix+5)"), labels (at the start of
 * a line, the colon optional; or any name followed by a colon) and local
 * labels (.name, under the last global one), expressions, comments (; and
 * //), and the directives
 *
 *   ORG  EQU  =  DEFL  DB DEFB BYTE DM DEFM  DZ  DC  DW DEFW WORD
 *   DS DEFS BLOCK  ALIGN  INCLUDE  INCBIN  IF IFDEF IFNDEF ELSE ENDIF
 *   ASSERT  DEVICE ZXSPECTRUM48 / ZXSPECTRUM128 [,ramtop] / AMSTRADCPC6128 /
 *   SEGAMAPPER / MSXASCII16 / MSXMAPPER / NONE  PAGE  SLOT
 *   SAVESNA  SAVEBIN  END  CPU Z80 / 6502
 *
 * CPU 6502 (or z51_asm_set_cpu) reads the instructions that follow as the 6502's (D-129), in
 * ca65's syntax, which the debugger writes (m6502isa): `lda #$12`, `lda #<label`, `lda #>label`,
 * `sta $0400,x`, `lda ($20),y`, `jmp (vector)`, `asl` or `asl a`; an address known under 100h is
 * the zero page's, `a:` before it keeps it absolute and `z:` asks for the zero page. The rest
 * (labels, expressions, directives) is the same on both CPUs.
 *
 * DEVICE ZXSPECTRUM48 leaves the memory as BASIC would after CLEAR ramtop
 * (5D5Bh by default): system variables, attributes, UDGs and the BASIC
 * stack, as SjASMPlus does, so a program can call the ROM and RET to BASIC.
 * DEVICE ZXSPECTRUM128 does the same with the 128K's banks: PAGE n puts bank
 * n at C000h (slot 3, the only one that changes; bank 0 first), and the 64K
 * view (z51_asm_memory) has bank 0 there, as the 128K starts. DEVICE
 * AMSTRADCPC6128 pages the 6128's extra banks 4-7 at 4000h (slot 1);
 * DEVICE SEGAMAPPER a cartridge's 16 KB banks at 8000h (slot 2, the Sega
 * mapper's; 0 and 1 are the ROM at 0000h and 4000h, bank 2 shown at the
 * start), Z51's own for the Master System and the Game Gear; DEVICE
 * MSXASCII16 an MSX MegaROM's (ASCII16) banks 2-63 at 4000h (slot 1; bank 0
 * the 64K's own there), Z51's own for the MSX1's banks; DEVICE MSXMAPPER the
 * MSX2's memory mapper's segments 4-7 at 4000h (slot 1; segment 2 the 64K's
 * own there, shown at the start), Z51's own for the MSX2's.
 *
 * Passes until the labels stop moving, then a last one that writes the 64K
 * image. Files are read through a reader the caller gives (the assembler
 * touches no file system); SAVESNA / SAVEBIN are listed as outputs, whose
 * bytes the caller asks for and writes.
 *
 * Thread-safety: none; one assembler per thread.
 */
#ifndef Z51_Z51_ASM_H
#define Z51_Z51_ASM_H

#include "core/defs.h"

#define Z51_BANK_COUNT 64   /* the most banks a device has (the Sega mapper's 1 MB) */

CORE_EXTERN_C_BEGIN

typedef struct Z51Asm Z51Asm;

typedef struct Z51AsmMessage {
    const char *file;          /* as it was opened; "" for none */
    int         line;          /* 1-based; 0 for none */
    bool        warning;
    char        text[200];
} Z51AsmMessage;

/* A source line that produced bytes: for debugging and listings. */
typedef struct Z51AsmLine {
    int      file;             /* z51_asm_file_name */
    int      line;
    uint16_t address;
    uint16_t length;
    int      bank;             /* a device with banks: the bank the bytes are in; -1 otherwise */
    uint8_t  widths;           /* the 65816's at the line's start: W65816ISA_M8 | W65816ISA_X8 */
} Z51AsmLine;

typedef enum Z51AsmOutputKind {
    Z51_ASM_OUTPUT_SNA,        /* SAVESNA "file",start */
    Z51_ASM_OUTPUT_BIN         /* SAVEBIN "file",address,length */
} Z51AsmOutputKind;

typedef struct Z51AsmOutput {
    Z51AsmOutputKind kind;
    char     path[512];        /* as written in the source */
    uint16_t start, length;
    int      device;           /* SAVESNA: 48 or 128 */
    int      bank;             /* SAVESNA on the 128K: the bank at C000h */
} Z51AsmOutput;

/* Reads a whole file (sources, INCBIN): a buffer from core_alloc, which the
 * assembler frees, or NULL when it cannot. */
typedef char *(*Z51AsmReader)(void *user, const char *path, size_t *length);

typedef enum Z51AsmCpu {
    Z51_ASM_Z80,               /* the default */
    Z51_ASM_6502,
    Z51_ASM_65816,             /* D-141 */
    Z51_ASM_SPC700,            /* D-141: the SNES's sound CPU */
    Z51_ASM_SM83               /* D-154: the Game Boy's */
} Z51AsmCpu;

Z51Asm *z51_asm_create(Z51AsmReader reader, void *user);
void z51_asm_destroy(Z51Asm *a);

/* The CPU each pass starts with (CPU changes it from there on). Before assembling. */
void z51_asm_set_cpu(Z51Asm *a, Z51AsmCpu cpu);

/* A symbol given from outside, before assembling (the compiler's names). */
void z51_asm_define(Z51Asm *a, const char *name, int32_t value);

/* True without errors. Assemble once per assembler. */
bool z51_asm_assemble_file(Z51Asm *a, const char *path);
bool z51_asm_assemble_text(Z51Asm *a, const char *name, const char *text);

size_t z51_asm_error_count(const Z51Asm *a);
size_t z51_asm_message_count(const Z51Asm *a);
const Z51AsmMessage *z51_asm_message_at(const Z51Asm *a, size_t i);

const uint8_t *z51_asm_memory(const Z51Asm *a);                 /* 64K */
bool z51_asm_used(const Z51Asm *a, uint16_t address);
/* The lowest and highest addresses written; false when nothing was. */
bool z51_asm_range(const Z51Asm *a, uint16_t *low, uint16_t *high);

bool z51_asm_symbol(const Z51Asm *a, const char *name, int32_t *value);
size_t z51_asm_symbol_count(const Z51Asm *a);
const char *z51_asm_symbol_at(const Z51Asm *a, size_t i, int32_t *value);

size_t z51_asm_file_count(const Z51Asm *a);
const char *z51_asm_file_name(const Z51Asm *a, size_t i);
size_t z51_asm_line_count(const Z51Asm *a);
const Z51AsmLine *z51_asm_line_at(const Z51Asm *a, size_t i);

/* The last DEVICE: 0 none, 48 or 128. */
int z51_asm_device(const Z51Asm *a);
/* A bank's 16K of the final pass's last device with banks (the 128K's 5 and 2 are the memory
 * at 4000h and 8000h, the 6128's 1 at 4000h, the Sega mapper's 0 and 1 at 0000h and 4000h;
 * one never written is zeros), and whether the program wrote a byte of it. NULL: a bank the
 * device has not. */
const uint8_t *z51_asm_bank(const Z51Asm *a, int bank);
bool z51_asm_bank_used(const Z51Asm *a, int bank, uint16_t offset);

size_t z51_asm_output_count(const Z51Asm *a);
const Z51AsmOutput *z51_asm_output_at(const Z51Asm *a, size_t i);
/* An output's bytes, from core_alloc (the caller frees them). */
uint8_t *z51_asm_output_bytes(const Z51Asm *a, size_t i, size_t *size);

/* A 48K .sna of the image (FMT_ZX_SNA48_SIZE bytes), as SjASMPlus's
 * SAVESNA: the registers of USR start (BC = start, IY at the system
 * variables, IM 1), the start pushed under the BASIC stack (at 4000h when
 * the program overwrote that stack). */
void z51_asm_make_sna48(const Z51Asm *a, uint16_t start, uint8_t *out);
/* A 128K .sna with `bank` at C000h (FMT_ZX_SNA128_MAX bytes room);
 * returns its size. */
size_t z51_asm_make_sna128(const Z51Asm *a, uint16_t start, int bank, uint8_t *out);

CORE_EXTERN_C_END

#endif /* Z51_Z51_ASM_H */
