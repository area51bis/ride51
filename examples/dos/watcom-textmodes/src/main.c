/* ---------------------------------------------------------------
 *  watcom-textmodes — text modes of every size in C (Open Watcom,
 *  real mode), written straight into B800:0000: each cell two
 *  bytes, the character and its attribute (background << 4 |
 *  foreground). The program reads the size the BIOS set from its
 *  data area (columns at 0040:004A, rows - 1 at 0040:0084), so
 *  the same drawing fits all of them:
 *   - 80 x 25 (mode 3), 40 x 25 (mode 1);
 *   - 80 x 50: mode 3 and the 8x8 font (INT 10h AX=1112h);
 *   - 132 x 60: VESA's text mode 10Ch (INT 10h AX=4F02h).
 *  In each, the attribute's bit 7 made bright backgrounds instead
 *  of blinking (AX=1003h, BL=0): 16 backgrounds, not 8; the
 *  cursor hidden (AH=01h, CX=2000h).
 *  SPACE: the next mode; ESC quits.
 * --------------------------------------------------------------- */
#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <stdio.h>

static unsigned short __far *const screen = (unsigned short __far *)MK_FP(0xB800, 0);
static int cols, rows;

static void int10(unsigned ax, unsigned bx, unsigned cx)
{
    union REGS r;
    r.w.ax = ax;
    r.w.bx = bx;
    r.w.cx = cx;
    int86(0x10, &r, &r);
}

/* the size the BIOS keeps in its data area */
static void read_size(void)
{
    cols = *(unsigned short __far *)MK_FP(0x40, 0x4A);
    rows = *(unsigned char __far *)MK_FP(0x40, 0x84) + 1;
}

static void put(int x, int y, int ch, int attr)
{
    screen[y * cols + x] = (unsigned short)(attr << 8 | (unsigned char)ch);
}

static void print(int x, int y, const char *s, int attr)
{
    for (; *s && x < cols; s++, x++) put(x, y, *s, attr);
}

/* a frame of line characters (code page 437) */
static void frame(int x1, int y1, int x2, int y2, int attr)
{
    int x, y;
    for (x = x1 + 1; x < x2; x++) { put(x, y1, 0xCD, attr); put(x, y2, 0xCD, attr); }
    for (y = y1 + 1; y < y2; y++) { put(x1, y, 0xBA, attr); put(x2, y, 0xBA, attr); }
    put(x1, y1, 0xC9, attr); put(x2, y1, 0xBB, attr);
    put(x1, y2, 0xC8, attr); put(x2, y2, 0xBC, attr);
}

/* the screen: a frame, the 16 x 16 attributes, the 256 characters
 * where they fit */
static void draw(const char *name)
{
    char line[80];
    int x, y, i;
    int10(0x1003, 0, 0);                                        /* no blinking */
    int10(0x0100, 0, 0x2000);                                   /* no cursor */
    read_size();
    for (i = 0; i < cols * rows; i++) screen[i] = 0x1720;      /* blue, grey spaces */
    frame(0, 0, cols - 1, rows - 1, 0x1F);
    sprintf(line, " %s: %d x %d ", name, cols, rows);
    print(2, 0, line, 0x1E);
    for (y = 0; y < 16 && y + 2 < rows - 1; y++)                /* the attributes */
        for (x = 0; x < 16 && 2 + x * 2 < cols - 1; x++) {
            put(2 + x * 2, 2 + y, 'A', y << 4 | x);
            put(3 + x * 2, 2 + y, ' ', y << 4 | x);
        }
    if (cols >= 70) {                                           /* the characters */
        for (i = 0; i < 256; i++) put(36 + i % 32, 2 + i / 32, i, 0x1F);
    }
    if (rows > 20) print(2, rows - 2, "SPACE: the next mode   ESC: quit", 0x1B);
}

int main(void)
{
    int shown = 0, key = 0;
    while (key != 27) {
        switch (shown) {
        case 0: int10(0x0003, 0, 0); draw("Mode 3"); break;
        case 1: int10(0x0001, 0, 0); draw("Mode 1"); break;
        case 2:
            int10(0x0003, 0, 0);
            int10(0x1112, 0, 0);           /* the 8x8 font: 50 rows */
            draw("Mode 3, the 8x8 font");
            break;
        default:
            int10(0x4F02, 0x10C, 0);       /* VESA 132 x 60 */
            draw("VESA 10Ch");
            break;
        }
        key = getch();
        shown = (shown + 1) % 4;
    }
    int10(0x0003, 0, 0);
    return 0;
}
