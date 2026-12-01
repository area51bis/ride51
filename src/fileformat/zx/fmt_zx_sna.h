/*
 * fileformat/zx/fmt_zx_sna.h - The SNA snapshot format, as bytes (06 §1).
 *
 * The 48K SNA is a 27-byte header (the registers) and the 48 KB of RAM;
 * PC is on the stack. The 128K SNA is the 48K one (4000h-FFFFh with the bank
 * paged at C000h) followed by PC, port 7FFDh, the TR-DOS flag and the other
 * five banks, in order (the paged bank is not repeated; when it is 2 or 5,
 * which are also at 8000h and 4000h, it is stored again: six banks follow).
 *
 * Only the format: what a running machine saves (emu/zx/zx_snapshot) and
 * what an assembler or compiler writes (z51) both go through here.
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_ZX_FMT_ZX_SNA_H
#define FILEFORMAT_ZX_FMT_ZX_SNA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define FMT_ZX_SNA_HEADER   27u
#define FMT_ZX_BANK_SIZE    16384u
#define FMT_ZX_SNA48_SIZE   (FMT_ZX_SNA_HEADER + 3u * FMT_ZX_BANK_SIZE)
#define FMT_ZX_SNA128_SIZE  (FMT_ZX_SNA48_SIZE + 4u + 5u * FMT_ZX_BANK_SIZE)
#define FMT_ZX_SNA128_MAX   (FMT_ZX_SNA48_SIZE + 4u + 6u * FMT_ZX_BANK_SIZE)

/* The registers of the header, as the format stores them. */
typedef struct FmtZxSnaRegs {
    uint8_t  i, r, im, border;
    bool     iff2;
    uint16_t hl2, de2, bc2, af2;
    uint16_t hl, de, bc, iy, ix, af, sp;
} FmtZxSnaRegs;

void fmt_zx_sna_write_header(const FmtZxSnaRegs *regs, uint8_t out[FMT_ZX_SNA_HEADER]);
void fmt_zx_sna_read_header(const uint8_t in[FMT_ZX_SNA_HEADER], FmtZxSnaRegs *regs);

/* A 128K SNA into `out` (FMT_ZX_SNA128_MAX bytes): the header, the banks
 * 5, 2 and `page` (the one at C000h), PC, port 7FFDh (`port_7ffd`), TR-DOS
 * off, then the others from 0 up. `banks[n]` is bank n's 16 KB. Returns
 * the size: FMT_ZX_SNA128_SIZE, or _MAX when `page` is 2 or 5. */
size_t fmt_zx_sna128_write(const FmtZxSnaRegs *regs, uint16_t pc, uint8_t port_7ffd,
                           const uint8_t *const banks[8], uint8_t *out);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_ZX_FMT_ZX_SNA_H */
