/*
 * emu/atari/atari_antic.h - ANTIC: the display list, its DMA, the NMIs, WSYNC (22 §4, D-148).
 *
 * ANTIC runs a cycle at a time behind the CPU (atari_antic_run up to the cycle the CPU is
 * at). Each line it makes a table of what each of its 114 cycles does: missile DMA at 0, the
 * display list's instruction at 1, players at 2-5, an LMS's or jump's address at 6-7, the
 * playfield's fetches (names, a font's rows, bitmaps: every 2, 4 or 8 cycles from cycle
 * 28/20/12 for bitmaps, 26/18/10 for names by width, a name's row 3 cycles later; HSCROL
 * widens the fetch a step and delays it HSCROL / 2 cycles; past cycle 105 a fetch takes the
 * data bus instead of the bus), and the nine refreshes from cycle 25 every 4 (a blocked one
 * on the next free cycle, one at a time). The cycles whose DMA takes the bus halt the CPU
 * (its HALT: the machine asks atari_antic_holds); so does WSYNC (RDY: read cycles only) from
 * the cycle after the write's next until cycle 105, of this line if written by cycle 103.
 *
 * The display list runs on lines 8-247: a mode line's instruction (DLI bit 7, LMS 6, VSCROL
 * 5, HSCROL 4, the mode 2-F; 0 blank lines, 1 a jump, $41 a jump that waits for the vertical
 * blank) on its first line; its lines from the row VSCROL where a scrolled region starts to
 * the row VSCROL where one ends. The bitmaps and names fetched on the first line go into the
 * line buffer the next lines repeat; the font's rows come every line. A fetch's pixels go to
 * the codes GTIA draws the line from (atari_gtia.h), within the playfield's width. A DLI's
 * NMI comes on its mode line's last line, the VBI's at line 248, at cycle 8 (NMIST at 7).
 *
 * Time: EmuTime counts CPU cycles; line `line` of the frame starts at `line_start`.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_ATARI_ATARI_ANTIC_H
#define EMU_ATARI_ATARI_ANTIC_H

#include "emu/atari/atari_gtia.h"
#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define ATARI_LINE_CYCLES  114u
#define ATARI_NTSC_LINES   262u
#define ATARI_PAL_LINES    312u
#define ATARI_DISPLAY_TOP  8u      /* the display list's first line */
#define ATARI_VBLANK_LINE  248u    /* its end, the VBI's line */
#define ATARI_LINE_BUFFER  48u

/* NMIEN's and NMIST's bits. */
#define ATARI_NMI_DLI   0x80u
#define ATARI_NMI_VBI   0x40u
#define ATARI_NMI_RESET 0x20u

/* The machine, for ANTIC: the CPU's /NMI and its data bus. */
typedef struct AtariAnticBus {
    void    *user;
    void   (*nmi)(void *user, EmuTime at);    /* an edge at cycle `at` */
    void   (*cancel_nmi)(void *user);         /* the edge given and not taken withdrawn */
    const uint8_t *data;                      /* the CPU's last access's byte on the bus */
} AtariAnticBus;

/* A line's cycles from cycle 8 on and their chains as built from what they are made of (its
 * key: the mode, the first line or not, the width, the playfield DMA's edges, phantom DMA,
 * cycles 0-7's actions): kept, the lines repeating a few (22 §3's budget). */
#define ATARI_ANTIC_PATTERNS 8u
#define ATARI_ANTIC_KEY      16u
typedef struct AtariAnticPattern {
    bool    valid;
    uint8_t key[ATARI_ANTIC_KEY];
    uint8_t action[ATARI_LINE_CYCLES - 8u];
    uint8_t fetch[ATARI_LINE_CYCLES - 8u];
    uint8_t next_busy[ATARI_LINE_CYCLES + 1u];
    uint8_t next_stop[ATARI_LINE_CYCLES + 1u];
    uint8_t next_act[ATARI_LINE_CYCLES + 1u];
} AtariAnticPattern;

typedef struct AtariAntic {
    AtariGtia     *gtia;
    AtariAnticBus  bus;
    const uint8_t *const *read;   /* the CPU's pages to read (2 KB; NULL: I/O, open) */
    const uint8_t *bank;          /* 4000h-7FFFh as ANTIC sees it (NULL: as the CPU) */
    unsigned       lines;         /* the frame's */
    uint32_t       frames;        /* the frames completed */
    uint64_t       pictures;      /* the pictures completed (GTIA's, at line 248) */
    EmuTime        picture_at;    /* when the last one was */
    /* Where it is: the next cycle to run, its line and the line's start. */
    EmuTime        now, line_start;
    unsigned       line;
    /* The registers. */
    uint8_t        dmactl, chactl, hscrol, vscrol, pmbase, chbase, nmien, nmist;
    uint8_t        chbase_next;   /* CHBASE written, in effect from `chbase_at` */
    EmuTime        chbase_at;
    uint16_t       dlist, memscan;
    /* The mode line. */
    uint8_t        ir, mode;
    uint8_t        row, end_row;  /* the row counter (4 bits), the last row */
    bool           first;         /* the mode line's first line */
    bool           last;          /* this line is its last (decided on cycle 6) */
    bool           deciding;      /* a mode line's line: its last row and DLI on cycle 6 */
    bool           hires_mode;    /* the last mode line's a hires one (2, 3, F) */
    uint8_t        phantom_at;    /* phantom player DMA: its first cycle (0: none) */
    uint8_t        bus_read;      /* a virtual fetch (A_*_BUS) finished the cycle after ... */
    uint8_t        bus_read_k;    /* ... its fetch's index: it takes that cycle's CPU byte */
    uint8_t        dma_byte;      /* the last DMA's byte ... */
    EmuTime        dma_at;        /* ... and its cycle */
    bool           new_line;      /* the next line starts a mode line */
    bool           vs, vs_prev;   /* vertical scrolling on it, on the one before */
    bool           ends_scroll;   /* it ends a scrolled region: its last row VSCROL */
    bool           waiting;       /* after a JVB: until the vertical blank */
    bool           dl_fetch;      /* this line's instruction comes at cycle 1 */
    uint8_t        nmi_due;       /* this line's NMI at cycle 8 (ATARI_NMI_DLI or _VBI) */
    /* WSYNC: the CPU's read cycles from `wsync_from` until `wsync_until` wait. */
    EmuTime        wsync_from, wsync_until;
    /* The line's cycles: what each does, its fetch's index, the next one taking the bus, the
     * next one taking it or reading the CPU's byte on it (the CPU stops there for ANTIC), the
     * next one ANTIC has something to do on (ATARI_LINE_CYCLES: the line's end). */
    uint8_t        action[ATARI_LINE_CYCLES];
    uint8_t        fetch[ATARI_LINE_CYCLES];
    uint8_t        next_busy[ATARI_LINE_CYCLES + 1u];
    uint8_t        next_stop[ATARI_LINE_CYCLES + 1u];
    uint8_t        next_act[ATARI_LINE_CYCLES + 1u];
    AtariAnticPattern patterns[ATARI_ANTIC_PATTERNS];
    /* The playfield's pixels this line: from color clock `pf_x`, within [win_lo, win_hi). */
    unsigned       pf_x, win_lo, win_hi;
    /* The playfield DMA's start and end cycles once the line has passed them (0: not yet; a
     * DMACTL or HSCROL change moves only those to come), the last cycle they were checked. */
    uint8_t        start_latched, end_latched, edges_seen;
    uint8_t        buffer[ATARI_LINE_BUFFER];   /* the names or bitmaps of the first line */
    uint8_t        an[ATARI_GTIA_CLOCKS + 4u];  /* the codes sent to GTIA */
} AtariAntic;

/* Power on: the registers cleared, at line 0 of a frame starting at `now`; `pal` the frame's
 * 312 lines (else 262). */
void atari_antic_init(AtariAntic *antic, AtariGtia *gtia, const AtariAnticBus *bus,
                      const uint8_t *const *read, bool pal, EmuTime now);

/* /RESET: NMIEN and DMACTL cleared. */
void atari_antic_reset(AtariAntic *antic);

/* The 400/800's Reset key at cycle `at`: NMIST's bit 5 and an NMI (NMIEN does not mask it). */
void atari_antic_reset_key(AtariAntic *antic, EmuTime at);

/* Runs the cycles before `until`. */
void atari_antic_run(AtariAntic *antic, EmuTime until);

/* Whether the CPU's cycle `at` (run already) waits: ANTIC's DMA takes the bus, or WSYNC
 * holds a read cycle (`write`: a write cycle, which RDY lets run). */
bool atari_antic_holds(const AtariAntic *antic, EmuTime at, bool write);

/* The first cycle after `at` that may hold the CPU (or where ANTIC decides it: the next
 * line's start). */
EmuTime atari_antic_next_hold(const AtariAntic *antic, EmuTime at);

/* Register `reg` (0-0Fh) read or written at cycle `at` (run through it already); a read
 * without effects is the same. */
uint8_t atari_antic_read(const AtariAntic *antic, uint8_t reg, EmuTime at);
void    atari_antic_write(AtariAntic *antic, uint8_t reg, uint8_t value, EmuTime at);

/* The color clock of the frame at cycle `at` (GTIA's time). */
uint32_t atari_antic_clock(const AtariAntic *antic, EmuTime at);

CORE_EXTERN_C_END

#endif /* EMU_ATARI_ATARI_ANTIC_H */
