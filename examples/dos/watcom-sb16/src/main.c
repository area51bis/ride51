/* ---------------------------------------------------------------
 *  watcom-sb16 — the Sound Blaster 16 by hand, in C (Open Watcom,
 *  real mode), no library:
 *   - where the card is, from BLASTER in the environment
 *     (A220 I5 D1 H5 T6: port, IRQ, 8 and 16-bit DMA, type);
 *   - the DSP reset and its version (4.xx: a SB16);
 *   - 16-bit stereo sound through DMA channel 5 (a word channel),
 *     auto-initialized: the buffer in DOS memory (_dos_allocmem),
 *     not across a 128 KB boundary, played round and round, each
 *     half filled again while the other one plays, found from the
 *     DMA's address;
 *   - its OPL3: NEW (stereo, 18 channels), each channel to the
 *     left or the right (C0h bits 4 and 5), chords on both sides.
 *  A tone that moves from one side to the other, under chords.
 *  ESC quits.
 * --------------------------------------------------------------- */
#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define inportb inp
#define outportb outp

#define RATE 22050
#define HALF 2048                       /* stereo frames in each half */

static int base = 0x220, dma16 = 5;
static unsigned long buffer;            /* its physical address */
static short half[HALF * 2];            /* a half, left and right */
static unsigned phase, pan;             /* 16.16 fractions of a turn: 65536 a turn */
static short sine[256];                 /* a turn in -32767..32767 */

/* ---- the DSP ------------------------------------------------- */

static void dsp_write(int value)
{
    while (inportb(base + 0x0C) & 0x80) {}
    outportb(base + 0x0C, value);
}

static int dsp_read(void)
{
    while (!(inportb(base + 0x0E) & 0x80)) {}
    return inportb(base + 0x0A);
}

static int dsp_reset(void)
{
    int i;
    outportb(base + 0x06, 1);
    for (i = 0; i < 100; i++) inportb(base + 0x06);     /* 3 microseconds */
    outportb(base + 0x06, 0);
    for (i = 0; i < 1000; i++)
        if (inportb(base + 0x0E) & 0x80) return inportb(base + 0x0A) == 0xAA;
    return 0;
}

static void read_blaster(void)
{
    const char *b = getenv("BLASTER");
    for (; b != NULL && *b; b++) {
        if (*b == 'A') base = (int)strtol(b + 1, NULL, 16);
        if (*b == 'H') dma16 = atoi(b + 1);
    }
}

/* ---- the OPL3 -------------------------------------------------- */

static void opl(int array, int reg, int value)
{
    int port = base + (array ? 2 : 0);
    int i;
    outportb(port, reg);
    for (i = 0; i < 6; i++) inportb(port);
    outportb(port + 1, value);
    for (i = 0; i < 35; i++) inportb(port);
}

/* channel ch (0-8) of an array: a soft organ voice, to `side`
 * (0x10 left, 0x20 right), its note's frequency number and block */
static void opl_note(int array, int ch, int side, int fnum, int block)
{
    static const int OP[9] = { 0, 1, 2, 8, 9, 10, 16, 17, 18 };
    int m = OP[ch], c = OP[ch] + 3;
    opl(array, 0x20 + m, 0x01); opl(array, 0x20 + c, 0x01);   /* multiple 1 */
    opl(array, 0x40 + m, 0x18); opl(array, 0x40 + c, 0x04);   /* levels */
    opl(array, 0x60 + m, 0xF2); opl(array, 0x60 + c, 0xF2);   /* attack, decay */
    opl(array, 0x80 + m, 0x54); opl(array, 0x80 + c, 0x56);   /* sustain, release */
    opl(array, 0xC0 + ch, side | 0x06);                       /* side, feedback 3 */
    opl(array, 0xA0 + ch, fnum & 0xFF);
    opl(array, 0xB0 + ch, 0x20 | block << 2 | fnum >> 8);     /* key on */
}

static void opl_off(int array, int ch)
{
    opl(array, 0xB0 + ch, 0);
}

/* a chord of three notes (F-numbers at block 4) on a side's array */
static void chord(int array, int side, const int *f)
{
    int i;
    for (i = 0; i < 3; i++) {
        opl_off(array, i);
        opl_note(array, i, side, f[i], 4);
    }
}

/* ---- the PCM tone ---------------------------------------------- */

/* sine without floating point: a parabola for each half turn */
static void make_sine(void)
{
    int i;
    for (i = 0; i < 256; i++) {
        long x = (i & 127) - 64;
        long v = 32767 - x * x * 32767 / 4096;
        sine[i] = (short)(i < 128 ? v : -v);
    }
}

/* where the tone is, 0 (left) to 256 (right) */
static int side(void)
{
    return (sine[(pan >> 8) & 255] + 32768L) >> 8;
}

/* the next half: a 440 Hz tone, its loudness moving between the sides */
static void fill(void)
{
    int i;
    for (i = 0; i < HALF; i++) {
        long s = sine[(phase >> 8) & 255] / 6, p = side();
        half[i * 2] = (short)(s * (256 - p) >> 8);
        half[i * 2 + 1] = (short)(s * p >> 8);
        phase += (unsigned)(65536L * 440 / RATE);
        if ((i & 63) == 0) pan += 48;                      /* a turn in about 4 s */
    }
}

/* the half put into the buffer at `at` bytes on */
static void put(unsigned at)
{
    _fmemcpy(MK_FP((unsigned)(buffer >> 4), (unsigned)(buffer & 15) + at), half, sizeof half);
}

/* DMA channel 5-7: word addresses, a page register each */
static void dma_start(void)
{
    static const int PAGE[4] = { 0, 0x8B, 0x89, 0x8A };
    int ch = dma16 & 3, addr = 0xC0 + ch * 4, count = addr + 2;
    unsigned words = HALF * 2 * 2 - 1;                     /* both halves */
    outportb(0xD4, 4 | ch);                                /* masked */
    outportb(0xD8, 0);                                     /* the flip-flop */
    outportb(0xD6, 0x58 | ch);                             /* auto-init, read */
    outportb(addr, (buffer >> 1) & 0xFF);
    outportb(addr, (buffer >> 9) & 0xFF);
    outportb(PAGE[ch], (buffer >> 16) & 0xFE);
    outportb(count, words & 0xFF);
    outportb(count, words >> 8);
    outportb(0xD4, ch);                                    /* unmasked */
}

/* which half the DMA is in: 0 or 1 */
static int dma_half(void)
{
    int ch = dma16 & 3, addr = 0xC0 + ch * 4;
    unsigned lo, hi, at;
    outportb(0xD8, 0);
    lo = inportb(addr);
    hi = inportb(addr);
    at = ((hi << 8 | lo) - ((buffer >> 1) & 0xFFFF)) & 0xFFFF;
    return at >= HALF * 2;
}

int main(void)
{
    static const int CHORDS[4][3] = {           /* C, Am, F, G at block 4 */
        { 0x158, 0x1B2, 0x204 }, { 0x1B2, 0x204, 0x287 },
        { 0x1CA, 0x240, 0x2AE }, { 0x204, 0x287, 0x302 } };
    unsigned segment;
    int playing = 1, step = 0, version;
    clock_t next;
    read_blaster();
    if (!dsp_reset()) {
        printf("No Sound Blaster at %Xh\n", base);
        return 1;
    }
    dsp_write(0xE1);
    version = dsp_read() << 8;
    version |= dsp_read();
    if (version < 0x400) {
        printf("DSP %d.%02d: not a SB16\n", version >> 8, version & 0xFF);
        return 1;
    }
    /* 32 KB of DOS memory: a 16 KB buffer that does not cross 128 KB */
    if (_dos_allocmem(2048, &segment) != 0) {
        printf("No DOS memory\n");
        return 1;
    }
    buffer = (unsigned long)segment << 4;
    if ((buffer & 0x1FFFF) + 16384 > 0x20000) buffer = (buffer + 0x1FFFF) & ~0x1FFFFul;

    opl(1, 0x05, 1);                            /* NEW: the OPL3's own */
    opl(0, 0x01, 0x20);                         /* waveforms on */

    make_sine();
    fill();
    put(0);
    fill();
    put(sizeof half);
    dma_start();
    dsp_write(0x41);                            /* the rate */
    dsp_write(RATE >> 8);
    dsp_write(RATE & 0xFF);
    dsp_write(0xB6);                            /* 16-bit, auto-init, FIFO */
    dsp_write(0x30);                            /* stereo, signed */
    dsp_write((HALF * 2 - 1) & 0xFF);           /* a block: a half */
    dsp_write((HALF * 2 - 1) >> 8);

    {
        union REGS r;                           /* a clear screen */
        r.w.ax = 0x0003;
        int86(0x10, &r, &r);
    }
    cprintf("watcom-sb16: the Sound Blaster 16 by hand\r\n\r\n");
    cprintf("  BLASTER  %s\r\n", getenv("BLASTER") ? getenv("BLASTER") : "(none)");
    cprintf("  DSP      %d.%02d at %Xh, 16-bit DMA %d\r\n", version >> 8, version & 0xFF,
            base, dma16);
    cprintf("  PCM      %d Hz, 16-bit stereo, %d frames a half\r\n", RATE, HALF);
    cprintf("  OPL3     chords: the left on array 0, the right on array 1\r\n\r\n");
    cprintf("  ESC quits\r\n");

    next = clock();
    while (playing) {
        int playing_half = dma_half(), x;
        static int filled = 1;
        if (playing_half == filled) {           /* the other one is free */
            fill();
            put(filled ? 0 : sizeof half);
            inportb(base + 0x0F);               /* the 16-bit interrupt acknowledged */
            filled = !filled;
        }
        if (clock() >= next) {                  /* a chord a second, sides in turn */
            chord(step & 1, (step & 1) ? 0x20 : 0x10, CHORDS[(step >> 1) & 3]);
            next = clock() + CLOCKS_PER_SEC;
            step++;
        }
        x = side() * 60 / 256;                  /* where the tone is */
        {
            union REGS r;
            r.h.ah = 0x02;
            r.h.bh = 0;
            r.h.dh = 11;
            r.h.dl = 0;
            int86(0x10, &r, &r);
        }
        cprintf("  L [%*s*%*s] R", x, "", 60 - x, "");
        while (kbhit()) if (getch() == 27) playing = 0;
    }
    dsp_write(0xD9);                            /* the 16-bit auto-init ends */
    dsp_write(0xD5);
    for (step = 0; step < 6; step++) opl_off(step & 1, step >> 1);
    outportb(0xD4, 4 | (dma16 & 3));
    _dos_freemem(segment);
    return 0;
}
