/* ---------------------------------------------------------------
 *  watcom-mouse — a paint program with the mouse in C (Open
 *  Watcom, real mode), in VGA's mode 12h (640x480, 16 colors),
 *  through the DOS's mouse driver, INT 33h:
 *   - 00h: is there a mouse, and its buttons;
 *   - 01h / 02h: the cursor shown and hidden (hidden while the
 *     program draws, so it does not draw over it);
 *   - 03h: where it is and the buttons held;
 *   - 07h / 08h: the area it moves in.
 *  The left button paints in the color chosen from the bar at the
 *  top; the right one clears the canvas. ESC quits.
 * --------------------------------------------------------------- */
#include <conio.h>
#include <dos.h>
#include <i86.h>

#define BAR 24                  /* the colors' bar: its height */

static int color = 15;

static union REGS mouse(unsigned ax, unsigned cx, unsigned dx)
{
    union REGS r;
    r.w.ax = ax;
    r.w.cx = cx;
    r.w.dx = dx;
    int86(0x33, &r, &r);
    return r;
}

/* INT 10h AH=0Ch: a pixel (simple; see watcom-ega for fast ones) */
static void pixel(int x, int y, int c)
{
    union REGS r;
    r.h.ah = 0x0C;
    r.h.al = (unsigned char)c;
    r.h.bh = 0;
    r.w.cx = (unsigned)x;
    r.w.dx = (unsigned)y;
    int86(0x10, &r, &r);
}

static void box(int x, int y, int w, int h, int c)
{
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++) pixel(i, j, c);
}

static void print_at(int col, int row, const char *s, int c)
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
        r.h.bl = (unsigned char)c;
        int86(0x10, &r, &r);
    }
}

/* the bar: a square of each color, the one chosen framed */
static void bar(void)
{
    int c;
    for (c = 0; c < 16; c++) {
        box(c * 24 + 2, 2, 20, 20, c);
        if (c == color) {
            box(c * 24, 0, 24, 2, 15);
            box(c * 24, 22, 24, 2, 15);
        } else {
            box(c * 24, 0, 24, 2, 8);
            box(c * 24, 22, 24, 2, 8);
        }
    }
    print_at(50, 0, "Left: paint  Right: clear", 7);
    print_at(50, 1, "ESC: quit", 7);
}

/* setting the mode again clears the screen at once */
static void clear(void)
{
    union REGS r;
    r.w.ax = 0x0012;
    int86(0x10, &r, &r);
    bar();
}

/* a 3 x 3 brush along the line from (x1, y1) to (x2, y2) */
static void stroke(int x1, int y1, int x2, int y2)
{
    int dx = x2 > x1 ? x2 - x1 : x1 - x2, sx = x2 > x1 ? 1 : -1;
    int dy = y2 > y1 ? y2 - y1 : y1 - y2, sy = y2 > y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        int e2 = 2 * err;
        if (y1 > BAR) box(x1 - 1, y1 - 1, 3, 3, color);
        if (x1 == x2 && y1 == y2) break;
        if (e2 > -dy) { err -= dy; x1 += sx; }
        if (e2 < dx) { err += dx; y1 += sy; }
    }
}

int main(void)
{
    union REGS r;
    int lastx = -1, lasty = -1;
    clear();
    if (mouse(0x0000, 0, 0).w.ax == 0) {
        r.w.ax = 0x0003;
        int86(0x10, &r, &r);
        cputs("No mouse driver\r\n");
        return 1;
    }
    mouse(0x0007, 1, 638);                   /* the brush's room */
    mouse(0x0008, 1, 478);
    mouse(0x0001, 0, 0);
    for (;;) {
        int x, y, buttons;
        if (kbhit() && getch() == 27) break;
        r = mouse(0x0003, 0, 0);
        buttons = r.w.bx;
        x = r.w.cx;
        y = r.w.dx;
        if ((buttons & 1) && y < BAR) {          /* a color chosen */
            mouse(0x0002, 0, 0);
            color = x / 24 < 16 ? x / 24 : color;
            bar();
            mouse(0x0001, 0, 0);
            lastx = -1;
        } else if (buttons & 1) {
            mouse(0x0002, 0, 0);
            stroke(lastx < 0 ? x : lastx, lastx < 0 ? y : lasty, x, y);
            mouse(0x0001, 0, 0);
            lastx = x;
            lasty = y;
        } else {
            lastx = -1;
        }
        if (buttons & 2) {
            mouse(0x0002, 0, 0);
            clear();
            mouse(0x0001, 0, 0);
        }
    }
    mouse(0x0002, 0, 0);
    r.w.ax = 0x0003;
    int86(0x10, &r, &r);
    return 0;
}
