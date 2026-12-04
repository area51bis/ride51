/* ---------------------------------------------------------------
 *  watcom32-vesa — VESA's SVGA modes from 32-bit C (Open Watcom,
 *  DOS/4GW), through VBE 2.0 as games of the time did:
 *   - VBE's calls are real-mode INT 10h, made through DPMI 0300h
 *     with a buffer below 1 MB (DPMI 0100h);
 *   - 4F00h: the card, its memory and its modes; 4F01h: a mode's
 *     size, bits a pixel, bytes a line and frame buffer;
 *   - 101h, 640x480 in 256 colors, drawn through the 64 KB
 *     window at A0000h, its banks moved with 4F05h;
 *   - 111h and 112h, 640x480 in 16 and 32-bit color, drawn
 *     straight into the linear frame buffer (DPMI 0800h maps it);
 *   - the ROM's 8x16 font (INT 10h AX=1130h) for the text;
 *   - each picture made a line at a time in a buffer, from tables
 *     made once, and copied to the screen at once, as games did:
 *     no call, multiplication or division for each pixel.
 *  SPACE: the next mode; ESC quits.
 * --------------------------------------------------------------- */
#include <conio.h>
#include <i86.h>
#include <stdio.h>
#include <string.h>

/* DPMI 0300h's real-mode registers */
typedef struct {
    unsigned long edi, esi, ebp, reserved, ebx, edx, ecx, eax;
    unsigned short flags, es, ds, fs, gs, ip, cs, sp, ss;
} RealRegs;

typedef struct {
    int mode, bits;
    unsigned pitch;                 /* bytes a line */
    unsigned char *lfb;             /* NULL: through the window */
} Mode;

static unsigned short low_segment;  /* the buffer below 1 MB */
static unsigned char *low;
static unsigned long video_kb;
static const unsigned char *font;   /* the ROM's 8x16 */

/* INT 10h in real mode; AX afterwards (004Fh: VBE did it) */
static unsigned bios(RealRegs *rr)
{
    union REGS r;
    struct SREGS s;
    segread(&s);
    memset(&r, 0, sizeof r);
    r.w.ax = 0x0300;
    r.h.bl = 0x10;
    r.x.edi = (unsigned)rr;
    s.es = s.ds;
    int386x(0x31, &r, &r, &s);
    return (unsigned)(rr->eax & 0xFFFF);
}

static unsigned vbe(unsigned ax, unsigned bx, unsigned cx, unsigned dx, unsigned di)
{
    RealRegs rr;
    memset(&rr, 0, sizeof rr);
    rr.eax = ax;
    rr.ebx = bx;
    rr.ecx = cx;
    rr.edx = dx;
    rr.edi = di;
    rr.es = low_segment;
    return bios(&rr);
}

static unsigned char *map_physical(unsigned long address, unsigned long size)
{
    union REGS r;
    r.w.ax = 0x0800;
    r.w.bx = (unsigned short)(address >> 16);
    r.w.cx = (unsigned short)address;
    r.w.si = (unsigned short)(size >> 16);
    r.w.di = (unsigned short)size;
    int386(0x31, &r, &r);
    return r.w.cflag ? NULL : (unsigned char *)((unsigned long)r.w.bx << 16 | r.w.cx);
}

static int setup(void)
{
    union REGS r;
    RealRegs rr;
    r.w.ax = 0x0100;                            /* 4 KB below 1 MB */
    r.w.bx = 256;
    int386(0x31, &r, &r);
    if (r.w.cflag) return 0;
    low_segment = r.w.ax;
    low = (unsigned char *)((unsigned long)low_segment << 4);
    memcpy(low, "VBE2", 4);
    if (vbe(0x4F00, 0, 0, 0, 0) != 0x004F || memcmp(low, "VESA", 4) != 0) return 0;
    video_kb = *(unsigned short *)(low + 18) * 64ul;
    memset(&rr, 0, sizeof rr);                  /* the font: ES:BP */
    rr.eax = 0x1130;
    rr.ebx = 0x0600;
    bios(&rr);
    font = (const unsigned char *)(((unsigned long)rr.es << 4) + (rr.ebp & 0xFFFF));
    return 1;
}

/* 4F01h: the mode's pitch and frame buffer; 0 if the card has not it */
static int find(Mode *m)
{
    unsigned char *info = low + 512;
    if (vbe(0x4F01, 0, (unsigned)m->mode, 0, 512) != 0x004F || !(info[0] & 1)) return 0;
    m->pitch = *(unsigned short *)(info + 16);
    m->lfb = NULL;
    if (m->bits > 8 && (info[0] & 0x80))
        m->lfb = map_physical(*(unsigned long *)(info + 40), video_kb * 1024ul);
    return m->bits == 8 || m->lfb != NULL;
}

/* ---- 256 colors through the window: an offset past 64 KB is a bank */

static int bank = -1;

static void put8(unsigned long at, unsigned char c)
{
    if ((int)(at >> 16) != bank) {
        bank = (int)(at >> 16);
        vbe(0x4F05, 0, 0, (unsigned)bank, 0);
    }
    ((unsigned char *)0xA0000)[at & 0xFFFF] = c;
}

/* `n` bytes of a line from `at`, the bank moved where the window ends */
static void copy8(unsigned long at, const unsigned char *from, unsigned n)
{
    while (n > 0) {
        unsigned offset = (unsigned)(at & 0xFFFF), part = 0x10000u - offset;
        if (part > n) part = n;
        put8(at, *from);                        /* the bank */
        memcpy((unsigned char *)0xA0000 + offset, from, part);
        at += part;
        from += part;
        n -= part;
    }
}

/* ---- a pixel in any of the three (the text) */

static void pixel(const Mode *m, int x, int y, unsigned long rgb)
{
    unsigned long at = (unsigned long)y * m->pitch;
    unsigned r = (unsigned)(rgb >> 16) & 255, g = (unsigned)(rgb >> 8) & 255, b = (unsigned)rgb & 255;
    switch (m->bits) {
    case 8: put8(at + x, (unsigned char)rgb); break;            /* rgb: the color's index */
    case 16: *(unsigned short *)(m->lfb + at + x * 2) = (unsigned short)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3); break;
    default: *(unsigned long *)(m->lfb + at + x * 4) = rgb & 0xFFFFFF; break;
    }
}

static void text(const Mode *m, int x, int y, const char *s, unsigned long color)
{
    int i, j;
    for (; *s; s++, x += 8) {
        const unsigned char *g = font + (unsigned char)*s * 16;
        for (j = 0; j < 16; j++)
            for (i = 0; i < 8; i++)
                if (g[j] & (0x80 >> i)) pixel(m, x + i, y + j, color);
    }
}

static unsigned char line[640 * 4];

/* 101h: the 256 colors of the default palette in squares, 16 rows of 28 lines */
static void picture8(const Mode *m)
{
    int x, y;
    for (y = 32; y < 480; y++) {
        if ((y - 32) % 28 == 0)
            for (x = 0; x < 640; x++) line[x] = (unsigned char)((y - 32) / 28 * 16 + x / 40);
        copy8((unsigned long)y * m->pitch, line, 640);
    }
    text(m, 8, 8, "101h: 640 x 480, 256 colors, through the window at A0000h (4F05h)", 15);
}

/* 111h and 112h: red across, green down, blue from the middle */
static void picture_rgb(const Mode *m, const char *name)
{
    static unsigned char red[640];
    static unsigned long dx2[640];
    static unsigned char blue[626];       /* by the distance squared / 256 (up to 160000) */
    int x, y;
    for (x = 0; x < 640; x++) {
        red[x] = (unsigned char)(x * 255 / 639);
        dx2[x] = (unsigned long)((x - 320) * (x - 320));
    }
    for (x = 0; x < 626; x++) {
        int d = (x * 256 + 128) / 400;
        blue[x] = (unsigned char)(d < 255 ? 255 - d : 0);
    }
    for (y = 0; y < 480; y++) {
        unsigned long dy2 = (unsigned long)((y - 240) * (y - 240));
        unsigned g = (unsigned)(y * 255 / 479);
        unsigned char *to = m->lfb + (unsigned long)y * m->pitch;
        if (m->bits == 16) {
            unsigned short *p = (unsigned short *)line;
            unsigned g16 = (g >> 2) << 5;
            for (x = 0; x < 640; x++)
                p[x] = (unsigned short)((red[x] >> 3) << 11 | g16 | blue[(dx2[x] + dy2) >> 8] >> 3);
            memcpy(to, line, 640 * 2);
        } else {
            unsigned long *p = (unsigned long *)line, g32 = (unsigned long)g << 8;
            for (x = 0; x < 640; x++)
                p[x] = (unsigned long)red[x] << 16 | g32 | blue[(dx2[x] + dy2) >> 8];
            memcpy(to, line, 640 * 4);
        }
    }
    text(m, 8, 8, name, 0xFFFFFF);
}

static void set_mode(int mode)
{
    union REGS r;
    r.w.ax = (unsigned short)mode;
    int386(0x10, &r, &r);
}

int main(void)
{
    static Mode modes[] = { { 0x101, 8 }, { 0x111, 16 }, { 0x112, 32 } };
    int m = 0, key = 0;
    if (!setup()) {
        printf("No VBE 2.0 card\n");
        return 1;
    }
    printf("VBE %u.%u, %lu KB\n", low[5], low[4], video_kb);
    while (key != 27) {
        Mode *mode = &modes[m];
        if (find(mode)) {
            /* bit 14: the linear frame buffer */
            vbe(0x4F02, (unsigned)mode->mode | (mode->lfb ? 0x4000 : 0), 0, 0, 0);
            bank = -1;
            if (mode->bits == 8) picture8(mode);
            else if (mode->bits == 16) picture_rgb(mode, "111h: 640 x 480, 16-bit color (65536), the linear frame buffer");
            else picture_rgb(mode, "112h: 640 x 480, 32-bit color (16.7 million), the linear frame buffer");
        }
        key = getch();
        m = (m + 1) % 3;
    }
    set_mode(3);
    return 0;
}
