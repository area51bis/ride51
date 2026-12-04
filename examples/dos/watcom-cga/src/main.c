/* ---------------------------------------------------------------
 *  watcom-cga — the CGA's graphics in C (Open Watcom, real mode),
 *  as a CGA game drew them; a VGA shows them too.
 *  Mode 4: 320x200 in 4 colors, the even lines at B800:0000 and
 *  the odd ones at B800:2000 (interleaved), 4 pixels a byte; its
 *  two palettes and the background through INT 10h AH=0Bh.
 *  Mode 6: 640x200 in 2 colors, 8 pixels a byte.
 *  SPACE: the next picture (palette 0, palette 1, bright, mode 6);
 *  ESC quits.
 * --------------------------------------------------------------- */
#include <conio.h>
#include <dos.h>
#include <i86.h>

static unsigned char __far *const cga = (unsigned char __far *)MK_FP(0xB800, 0);

static void set_mode(int mode)
{
    union REGS r;
    r.w.ax = mode;
    int86(0x10, &r, &r);
}

/* INT 10h AH=0Bh: BH 0 the background (and the intensity, bit 4),
 * BH 1 the palette (0: green, red, brown; 1: cyan, magenta, white) */
static void set_color(int what, int value)
{
    union REGS r;
    r.h.ah = 0x0B;
    r.h.bh = (unsigned char)what;
    r.h.bl = (unsigned char)value;
    int86(0x10, &r, &r);
}

/* the byte of line y: the even lines first, then the odd 8 KB on */
static unsigned line_offset(int y)
{
    return (y & 1) * 0x2000 + (y >> 1) * 80;
}

/* mode 4: 4 pixels a byte, the leftmost in bits 7-6 */
static void pixel4(int x, int y, int c)
{
    unsigned char __far *p = cga + line_offset(y) + (x >> 2);
    int shift = 6 - (x & 3) * 2;
    *p = (unsigned char)((*p & ~(3 << shift)) | (c << shift));
}

/* mode 6: 8 pixels a byte, the leftmost in bit 7 */
static void pixel6(int x, int y, int c)
{
    unsigned char __far *p = cga + line_offset(y) + (x >> 3);
    unsigned char bit = (unsigned char)(0x80 >> (x & 7));
    *p = (unsigned char)(c ? *p | bit : *p & ~bit);
}

/* a filled box of whole bytes: each line a byte of 4 pixels in c */
static void box4(int x, int y, int w, int h, int c)
{
    unsigned char fill = (unsigned char)(c * 0x55);   /* c in all 4 */
    int i, j;
    for (j = y; j < y + h; j++) {
        for (i = x >> 2; i < (x + w) >> 2; i++) cga[line_offset(j) + i] = fill;
    }
}

static void circle4(int cx, int cy, int r, int c)
{
    int x = r, y = 0, err = 1 - r;
    while (y <= x) {
        pixel4(cx + x, cy + y, c); pixel4(cx - x, cy + y, c);
        pixel4(cx + x, cy - y, c); pixel4(cx - x, cy - y, c);
        pixel4(cx + y, cy + x, c); pixel4(cx - y, cy + x, c);
        pixel4(cx + y, cy - x, c); pixel4(cx - y, cy - x, c);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

/* a line with Bresenham's steps, each point by `plot` */
static void line(int x1, int y1, int x2, int y2, int c, void (*plot)(int, int, int))
{
    int dx = x2 > x1 ? x2 - x1 : x1 - x2, sx = x2 > x1 ? 1 : -1;
    int dy = y2 > y1 ? y2 - y1 : y1 - y2, sy = y2 > y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        int e2 = 2 * err;
        plot(x1, y1, c);
        if (x1 == x2 && y1 == y2) break;
        if (e2 > -dy) { err -= dy; x1 += sx; }
        if (e2 < dx) { err += dx; y1 += sy; }
    }
}

/* text through the BIOS: in graphics modes it draws the ROM's font */
static void print_at(int col, int row, const char *s, int color)
{
    union REGS r;
    r.h.ah = 0x02;
    r.h.bh = 0;
    r.h.dh = (unsigned char)row;
    r.h.dl = (unsigned char)col;
    int86(0x10, &r, &r);
    for (; *s; s++) {
        r.h.ah = 0x0E;
        r.h.al = (unsigned char)*s;
        r.h.bl = (unsigned char)color;
        int86(0x10, &r, &r);
    }
}

/* mode 6: a fan of lines from the bottom's middle, 640 pixels across */
static void picture6(void)
{
    int x;
    set_mode(6);
    for (x = 0; x < 640; x += 16) line(320, 199, x, 16, 1, pixel6);
    line(0, 199, 639, 199, 1, pixel6);
    print_at(0, 0, "Mode 6: 640 x 200, 2 colors, 8 pixels a byte", 1);
}

/* mode 4: three bars of the palette's colors, circles over them */
static void picture4(int palette, int bright)
{
    int c;
    set_mode(4);
    set_color(1, palette);
    set_color(0, 1 | (bright ? 0x10 : 0));   /* a blue background */
    for (c = 1; c < 4; c++) box4(24 + (c - 1) * 96, 40, 80, 120, c);
    for (c = 0; c < 40; c += 4) circle4(160, 100, 20 + c, 3 - (c >> 2) % 3);
    print_at(0, 0, palette ? "Mode 4, palette 1" : "Mode 4, palette 0", 3);
    if (bright) print_at(18, 0, "bright", 3);
}

int main(void)
{
    int shown = 0, key = 0;
    while (key != 27) {
        switch (shown) {
        case 0: picture4(0, 0); break;
        case 1: picture4(1, 0); break;
        case 2: picture4(1, 1); break;
        default: picture6(); break;
        }
        key = getch();
        shown = (shown + 1) % 4;
    }
    set_mode(3);
    return 0;
}
