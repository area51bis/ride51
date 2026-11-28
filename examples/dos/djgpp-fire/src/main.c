/* ---------------------------------------------------------------
 *  djgpp-fire — 32-bit C for MS-DOS with DJGPP (gcc)
 *  Protected mode through DPMI: the VGA reached with a near
 *  pointer (sys/nearptr.h), ports with <pc.h>, the time with
 *  uclock(). Fire in mode 13h, drawn in memory and copied to the
 *  bottom half of the screen each retrace. Any key to quit.
 * --------------------------------------------------------------- */
#include <dpmi.h>
#include <pc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/nearptr.h>
#include <time.h>

#define WIDTH 320
#define HEIGHT 200
#define FIRE 100     /* rows of fire, at the bottom */

static unsigned char *vga;   /* 0xA0000 seen from our segment */
static unsigned char fire[WIDTH * (FIRE + 2)];

static void video_mode(int mode)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof r);
    r.x.ax = mode;
    __dpmi_int(0x10, &r);
}

/* black, red, yellow, white */
static void make_palette(void)
{
    int i;
    outportb(0x3C8, 0);
    for (i = 0; i < 256; i++) {
        int r = i < 64 ? i : 63;
        int g = i < 64 ? 0 : i < 128 ? i - 64 : 63;
        int b = i < 128 ? 0 : i < 192 ? i - 128 : 63;
        outportb(0x3C9, r);
        outportb(0x3C9, g);
        outportb(0x3C9, b);
    }
}

static void wait_retrace(void)
{
    while (inportb(0x3DA) & 8) {}
    while (!(inportb(0x3DA) & 8)) {}
}

/* each pixel: the average of the ones under it, a little cooler */
static void burn(void)
{
    int x, y;
    unsigned char *base = fire + WIDTH * FIRE;
    for (x = 0; x < WIDTH; x++) {
        base[x] = rand() & 1 ? 255 : 0;
        base[x + WIDTH] = rand() & 1 ? 255 : 0;
    }
    for (y = 0; y < FIRE; y++) {
        unsigned char *p = fire + y * WIDTH;
        for (x = 1; x < WIDTH - 1; x++) {
            int v = (p[x + WIDTH - 1] + p[x + WIDTH] + p[x + WIDTH + 1] + p[x + 2 * WIDTH]) >> 2;
            p[x] = v > 1 ? v - 2 : 0;
        }
    }
}

int main(void)
{
    int frames = 0;
    uclock_t start;
    if (!__djgpp_nearptr_enable()) {
        printf("No near pointers here (a DPMI host that does not allow them).\n");
        return 1;
    }
    vga = (unsigned char *)(0xA0000 + __djgpp_conventional_base);
    video_mode(0x13);
    make_palette();
    start = uclock();
    while (!kbhit()) {
        burn();
        wait_retrace();
        memcpy(vga + WIDTH * (HEIGHT - FIRE), fire, WIDTH * FIRE);
        frames++;
    }
    getkey();
    video_mode(0x03);
    __djgpp_nearptr_disable();
    printf("Hello from DJGPP: %d frames in %.1f seconds.\n", frames,
           (double)(uclock() - start) / UCLOCKS_PER_SEC);
    return 0;
}
