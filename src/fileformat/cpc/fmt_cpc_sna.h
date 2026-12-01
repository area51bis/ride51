/*
 * fileformat/cpc/fmt_cpc_sna.h - The Amstrad CPC's SNA snapshots: the
 * header's layout (as Caprice32's t_SNA_header, versions 1 to 3), shared
 * by the emulator's snapshots (emu/cpc/cpc_snapshot) and Z51's .sna, and
 * a snapshot written from a machine's state.
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_CPC_FMT_CPC_SNA_H
#define FILEFORMAT_CPC_FMT_CPC_SNA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define FMT_CPC_SNA_HEADER 256u
#define FMT_CPC_SNA_MAGIC  "MV - SNA"

/* The header's offsets. */
#define FMT_CPC_SNA_VERSION   0x10
#define FMT_CPC_SNA_AF        0x11
#define FMT_CPC_SNA_BC        0x13
#define FMT_CPC_SNA_DE        0x15
#define FMT_CPC_SNA_HL        0x17
#define FMT_CPC_SNA_R         0x19
#define FMT_CPC_SNA_I         0x1A
#define FMT_CPC_SNA_IFF1      0x1B
#define FMT_CPC_SNA_IFF2      0x1C
#define FMT_CPC_SNA_IX        0x1D
#define FMT_CPC_SNA_IY        0x1F
#define FMT_CPC_SNA_SP        0x21
#define FMT_CPC_SNA_PC        0x23
#define FMT_CPC_SNA_IM        0x25
#define FMT_CPC_SNA_AF2       0x26
#define FMT_CPC_SNA_BC2       0x28
#define FMT_CPC_SNA_DE2       0x2A
#define FMT_CPC_SNA_HL2       0x2C
#define FMT_CPC_SNA_GA_PEN    0x2E
#define FMT_CPC_SNA_GA_INKS   0x2F    /* 17: the pens, the border */
#define FMT_CPC_SNA_GA_MODE   0x40    /* the mode and ROM register */
#define FMT_CPC_SNA_GA_RAM    0x41
#define FMT_CPC_SNA_CRTC_SEL  0x42
#define FMT_CPC_SNA_CRTC_REGS 0x43    /* 18 */
#define FMT_CPC_SNA_UPPER_ROM 0x55
#define FMT_CPC_SNA_PPI       0x56    /* A, B, C, control */
#define FMT_CPC_SNA_AY_SEL    0x5A
#define FMT_CPC_SNA_AY_REGS   0x5B    /* 16 */
#define FMT_CPC_SNA_RAM_KB    0x6B    /* 2 */
#define FMT_CPC_SNA_MODEL     0x6D    /* version 2 */
#define FMT_CPC_SNA_CRTC_TYPE 0xA4    /* version 3 */
#define FMT_CPC_SNA_CRTC_MA   0xA5
#define FMT_CPC_SNA_CRTC_HCC  0xA9
#define FMT_CPC_SNA_CRTC_VCC  0xAB
#define FMT_CPC_SNA_CRTC_VLC  0xAC
#define FMT_CPC_SNA_CRTC_VTAC 0xAD
#define FMT_CPC_SNA_CRTC_HSW  0xAE
#define FMT_CPC_SNA_CRTC_VSW  0xAF
#define FMT_CPC_SNA_CRTC_FLAGS 0xB0   /* bit 0 VSYNC, bit 1 HSYNC, bit 7 the adjust */
#define FMT_CPC_SNA_GA_DELAY  0xB2
#define FMT_CPC_SNA_GA_COUNT  0xB3
#define FMT_CPC_SNA_INT       0xB4


/* What a written snapshot holds besides the memory: the CPU's registers as
 * a program starts (the others 0), the Gate Array, the CRTC, the PPI's
 * control, the model (SNA's: 0 the 464, 2 the 6128). */
typedef struct FmtCpcSna {
    uint16_t pc, sp;
    uint8_t  im;
    bool     interrupts;         /* IFF1 and IFF2 */
    uint8_t  mode_register;      /* the Gate Array's RMR (the mode, the ROMs) */
    uint8_t  inks[17];           /* hardware colours: the pens, the border */
    uint8_t  crtc[18];
    uint8_t  ppi_control;
    uint8_t  model;
} FmtCpcSna;

/* A version 2 snapshot of `s` and `ram` (64 or 128 KB) in `out`
 * (FMT_CPC_SNA_HEADER + ram_size bytes); its size. */
size_t fmt_cpc_sna_write(const FmtCpcSna *s, const uint8_t *ram, size_t ram_size,
                         uint8_t *out);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_CPC_FMT_CPC_SNA_H */
