/* ---------------------------------------------------------------
 *  watcom-ega — the EGA's and VGA's 16-color planar modes in C
 *  (Open Watcom, real mode): 0Dh (320x200), 10h (640x350) and
 *  12h (640x480, the VGA's). Each pixel's color is a bit in each
 *  of four planes at A000:0000, 8 pixels a byte.
 *   - write mode 2: a byte written puts its low 4 bits as the
 *     color of the pixels the bit mask (3CEh, 8) lets through;
 *   - the map mask (3C4h, 2): the planes a write reaches, so a
 *     whole byte of 8 pixels in one color is a single write;
 *   - the latches: a read loads the 4 planes' bytes, and a write
 *     in write mode 1 puts them back elsewhere: 32 pixels copied
 *     a byte.
 *  A bouncing block copied through the latches over a striped
 *  background. SPACE: the next mode; ESC quits.
 * --------------------------------------------------------------- */
#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <string.h>

#define SEQ 0x3C4               /* the sequencer: map mask is its register 2 */
#define GC 0x3CE                /* the graphics controller */

static unsigned char __far *const vram = (unsigned char __far *)MK_FP(0xA000, 0);

typedef struct {
    int mode, width, height;
    const char *name;
} Mode;

static const Mode MODES[] = {
    { 0x0D, 320, 200, "0Dh: 320 x 200, 16 colors (EGA)" },
    { 0x10, 640, 350, "10h: 640 x 350, 16 of 64 colors (EGA)" },
    { 0x12, 640, 480, "12h: 640 x 480, 16 colors (VGA)" },
};

static int width, height, pitch;    /* pitch: bytes a line */

static void set_mode(int mode)
{
    union REGS r;
    r.w.ax = mode;
    int86(0x10, &r, &r);
}

static void reg(int port, int index, int value)
{
    outpw(port, (unsigned)(value << 8 | index));
}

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

/* write mode 2: w pixels from x (x and w multiples of 8) on line y in c;
 * the bit mask lets all 8 through */
static void hline(int x, int y, int w, int c)
{
    unsigned char __far *p = vram + (unsigned)y * pitch + (x >> 3);
    int n = w >> 3;
    reg(GC, 5, 2);
    reg(GC, 8, 0xFF);
    while (n--) {
        volatile unsigned char latch = *p;   /* (a read loads the latches) */
        (void)latch;
        *p++ = (unsigned char)c;
    }
}

/* write mode 2 with the bit mask: a single pixel, the others kept from
 * the latches */
static void pixel(int x, int y, int c)
{
    unsigned char __far *p = vram + (unsigned)y * pitch + (x >> 3);
    volatile unsigned char latch;
    reg(GC, 5, 2);
    reg(GC, 8, 0x80 >> (x & 7));
    latch = *p;
    (void)latch;
    *p = (unsigned char)c;
}

/* write mode 1: `bytes` x h bytes (8 pixels each, all 4 planes) from
 * one place of video memory to another, through the latches */
static void copy(unsigned from, unsigned to, int bytes, int h)
{
    int i;
    reg(SEQ, 2, 0x0F);
    reg(GC, 5, 1);
    for (; h > 0; h--, from += pitch, to += pitch) {
        for (i = 0; i < bytes; i++) {
            volatile unsigned char latch = vram[from + i];
            (void)latch;
            vram[to + i] = 0;                /* (the byte written is not used) */
        }
    }
    reg(GC, 5, 0);
}

/* the background: stripes of the 16 colors, a diagonal of pixels */
static void background(void)
{
    int y, i;
    for (y = 0; y < height; y++) hline(0, y, width, (y * 16 / height));
    for (i = 0; i < height; i++) pixel((int)((long)i * width / height), i, 15);
}

/* the block, 32 x 32, drawn once below the screen's lines (video
 * memory has room: 64 KB a plane) and copied up as it moves; what was
 * under it is kept there too, and put back */
static void bounce(void)
{
    unsigned spare = (unsigned)height * pitch;          /* past the screen */
    unsigned saved = spare + 32u * pitch;
    int x = 8, y = 20, dx = 1, dy = 2, frames = 0, j;
    for (j = 0; j < 32; j++) hline(0, height + j, 32, j < 2 || j > 29 ? 15 : 4 + (j >> 3));
    copy((unsigned)y * pitch + x, saved, 4, 32);
    while (!kbhit()) {
        while (inp(0x3DA) & 8) {}
        while (!(inp(0x3DA) & 8)) {}
        copy(saved, (unsigned)y * pitch + x, 4, 32);        /* what was under it */
        x += dx;
        y += dy;
        if (x <= 0 || x + 4 >= pitch) dx = -dx;
        if (y <= 16 || y + 32 >= height) dy = -dy;
        copy((unsigned)y * pitch + x, saved, 4, 32);        /* kept */
        copy(spare, (unsigned)y * pitch + x, 4, 32);        /* the block */
        frames++;
    }
}

int main(void)
{
    int m = 0, key = 0;
    while (key != 27) {
        width = MODES[m].width;
        height = MODES[m].height;
        pitch = width / 8;
        set_mode(MODES[m].mode);
        background();
        reg(GC, 5, 0);
        reg(GC, 8, 0xFF);
        print_at(0, 0, MODES[m].name, 15);
        bounce();
        key = getch();
        m = (m + 1) % 3;
    }
    set_mode(3);
    return 0;
}
