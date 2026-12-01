/*
 * emu/cpc/cpc_crtc.h - The CPC's 6845 CRTC, in its five types (15 §4, D-083).
 *
 * Technical information from Longshot's "Amstrad CPC CRTC Compendium"
 * (Logon System, 1.11, CC BY-NC-ND) and its Shaker tests.
 *
 * One state machine, stepped a character (1 µs) at a time by the machine:
 * the character counter C0, the raster counter C9, the row counter C4, the
 * adjust counter C5, the HSYNC (C3l) and VSYNC (C3h) counters, the video
 * pointer VMA and VMA' (the next row's start). Before a step the outputs
 * describe the character the CRTC points at (cpc_crtc_ma, cpc_crtc_ra,
 * cpc_crtc_disp, `hsync`, `vsync`); a step moves to the next one.
 *
 * The types differ where the Compendium shows (the comments in
 * cpc_crtc.c give each rule's chapter):
 * - type 0 (HD6845S): its counters' fate decided at C0 = 0, 1 and 2: the
 *   last line of a frame evaluated while C0 < 2, the vertical adjust
 *   decided at C0 = 2 (C9 then compared with R5, C4 incremented once);
 *   a VSYNC needs C0 to reach 2 on the line before; R7 written to C4 starts
 *   one in mid-line (blocked when C0 < 2); R8's display skew;
 * - type 1 (UM6845R): plain counting, a C5 counter for the adjust, VMA from
 *   R12/R13 on every line while C4 = 0, R7 written to C4 starts a VSYNC at
 *   once, R3 written 0 ends a HSYNC; its status register;
 * - type 2 (MC6845): the "last line" state with its management, armed at
 *   C0 = 0 or by R4/R9 writes, reconsidered at the HSYNC's last character;
 *   VMA' from R12/R13 at C0 = R1 on the last line; a VSYNC condition met
 *   during HSYNC makes a ghost VSYNC (counted, no pin);
 * - types 3, 4 (the ASICs): C9 compared with R9 and R5 as "greater or
 *   equal" (no overflow), C4 kept at R4 in the adjust, VSYNC only at
 *   C9 = C0 = 0 and without the re-entry protection; R8's skew.
 * - reading (21): R12-R13 back on type 0, R14-R17 on all; type 1's status
 *   (bit 5: BORDER R6) and its register 31; the ASICs read by the number's
 *   3 low bits, R10 and R11 their statuses, BExxh like BFxxh.
 * All: VSYNC's re-entry protections, R3 changed during HSYNC (overflow),
 * interlace (19): each type's frame and C9 parities, the additional line
 * and the VSYNC in mid-line of even frames, the IVM's counting of C9 and
 * the raster it shows (C9.VMA), the VSYNC a line later on odd C4s.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_CPC_CPC_CRTC_H
#define EMU_CPC_CPC_CRTC_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define CPC_CRTC_TYPES     5
#define CPC_CRTC_REGISTERS 18

struct CpcCrtc;

/* What a type is (cpc_crtc.c's table). */
typedef struct CpcCrtcKind {
    const char *chip;            /* "HD6845S / UM6845" */
    uint8_t     hsync_zero;      /* HSYNC characters R3's low nibble 0 gives (0: none) */
    uint8_t     vsync_fixed;     /* VSYNC lines whatever R3 says (0: R3's high nibble) */
    uint8_t   (*read)(const struct CpcCrtc *crtc);     /* BFxxh */
    uint8_t   (*status)(const struct CpcCrtc *crtc);   /* BExxh */
    bool        skew;            /* R8's display skew (types 0, 3, 4) */
} CpcCrtcKind;

typedef struct CpcCrtc {
    const CpcCrtcKind *kind;
    uint8_t  type;               /* 0-4 */
    uint8_t  regs[CPC_CRTC_REGISTERS];
    uint8_t  selected;
    /* counters */
    uint8_t  hcc, vlc, vcc;      /* C0, C9, C4 */
    uint8_t  vtac;               /* C5: the adjust's lines (types 1, 2) */
    bool     adjusting;          /* in the vertical adjust ("additional management") */
    bool     line_end;           /* C0 = R0 as this character started: the line's last (a
                                  * write to R0 in it does not change that, but for
                                  * cpc_crtc_write_block's) */
    uint16_t ma;                 /* VMA: the address of the character pointed at */
    uint16_t ma_row;             /* VMA': the next row's start */
    uint8_t  hsync_count;        /* C3l */
    uint8_t  vsync_count;        /* C3h */
    /* outputs, for the character pointed at */
    bool     hdisp, vdisp;       /* the display on along the line, along the frame */
    uint8_t  hdisp_history;      /* hdisp before (bit n: n + 1 characters ago): R8's skew */
    bool     hsync, vsync;       /* the pins (a ghost VSYNC counts with the pin off) */
    bool     vsync_on;           /* a VSYNC counting (pin on or ghost) */
    /* states */
    bool     last_line;          /* types 0, 2: this line is the frame's last */
    bool     last_managed;       /* type 2: the last line may still be armed in this line */
    bool     last_before;        /* type 2: it was at the end of the last HSYNC */
    bool     c9_managed;         /* type 0: C0 reached 1 (C9 counts at the line's end) */
    bool     c4_armed;           /* type 0: C4 counts at the next C0 = 0 even if C0 stays 0 */
    bool     vsync_allowed;      /* type 0: C0 reached 2 on the line before */
    bool     vsync_blocked;      /* types 0-2: C4 = R7 has not changed since the last VSYNC */
    bool     vsync_counted;      /* type 0: a VSYNC started in mid-line counts from the next line */
    bool     mid_vsync;          /* a VSYNC due at C0 = R0 / 2 (interlace, even frame) */
    /* interlace (19) */
    bool     frame_odd;          /* ParityFrame */
    bool     parity_r6;          /* types 0, 2: ParityR6 (the next frame's parity) */
    bool     parity_c9;          /* types 0, 1, 3, 4: ParityC9 (bit 0 of the C9s in IVM) */
    bool     ivm_line;           /* type 0: IVM as the line started (C9's value, the display) */
    uint8_t  c9_ivm;             /* type 2: C9.IVM */
    uint8_t  ra;                 /* the raster the display uses (C9.VMA) */
    uint8_t  row_lines;          /* lines since C4 changed */
    bool     row_new;            /* C4 has just changed (or a frame started) */
    uint8_t  frames;             /* frames made (the ASICs' 16 frames timer) */
    bool     extra_line;         /* interlace: the additional line is being made */
} CpcCrtc;

void cpc_crtc_init(CpcCrtc *crtc, unsigned type);
void cpc_crtc_reset(CpcCrtc *crtc);

/* The type, and what it is. */
const CpcCrtcKind *cpc_crtc_kind(unsigned type);

/* The ports: select a register (BCxxh), write it (BDxxh), the status
 * (BExxh: type 1's; the ASICs' a mirror of BFxxh; else FFh) and read it
 * (BFxxh; the ASICs' R10 and R11 their statuses). A write takes effect on
 * the character the CRTC points at now, a read sees it. */
void    cpc_crtc_select(CpcCrtc *crtc, uint8_t value);
void    cpc_crtc_write(CpcCrtc *crtc, uint8_t value);
/* R0 written in the character where C0 = R0 ends the line all the same (the old value is
 * compared), but on type 1 (the Compendium, 13.7.1): enlarged on the frame's last line (C9 =
 * R9, C4 = R4, no adjust: Shaker D9's 63 then 189), or written by OUTI, OUTD, OTIR or OTDR
 * (cpc_crtc_write_block: their I/O on the instruction's 5th µs, the new value compared; 49
 * then 20 overflows C0). */
void    cpc_crtc_write_block(CpcCrtc *crtc, uint8_t value);
uint8_t cpc_crtc_status(const CpcCrtc *crtc);
uint8_t cpc_crtc_read(const CpcCrtc *crtc);

/* The character pointed at: its address lines and raster, and whether the
 * picture is on (else the border; R8's skew applied). */
CORE_INLINE uint16_t cpc_crtc_ma(const CpcCrtc *crtc)
{
    return crtc->ma;
}

CORE_INLINE uint8_t cpc_crtc_ra(const CpcCrtc *crtc)
{
    return crtc->ra;
}

bool cpc_crtc_disp(const CpcCrtc *crtc);

/* To the next character. */
void cpc_crtc_step(CpcCrtc *crtc);

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_CRTC_H */
