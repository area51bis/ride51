/* ---------------------------------------------------------------
 *  watcom32-plasma — 32-bit C for MS-DOS (DOS/4GW) with Open Watcom
 *  Flat model: 32-bit pointers, the VGA at 0xA0000, megabytes of
 *  memory with malloc and a custom keyboard handler (IRQ 1).
 *  Double-buffered plasma in mode 13h. ESC to quit.
 * --------------------------------------------------------------- */
#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH 320
#define HEIGHT 200
#define KEY_ESC 0x01

typedef struct {
    int frames;
    int keys;
    unsigned char last;     /* last scan code */
    int quit;
} State;

static State state;
static unsigned char *const vga = (unsigned char *)0xA0000;
static signed char sine[256];
static void (__interrupt __far *bios_keyboard)(void);

/* IRQ 1: records the key and lets the BIOS handle it too */
static void __interrupt __far keyboard(void)
{
    state.last = inp(0x60);
    if (!(state.last & 0x80)) state.keys++;
    if (state.last == KEY_ESC) state.quit = 1;
    _chain_intr(bios_keyboard);
}

static void video_mode(int mode)
{
    union REGS r;
    r.w.ax = mode;
    int386(0x10, &r, &r);
}

/* sine of 0..255 (full turn) in -127..127, without floating point */
static void make_sine(void)
{
    int i;
    for (i = 0; i < 256; i++) {
        int x = (i & 127) - 64;              /* one parabola per half wave */
        int v = 127 - (x * x * 127) / 4096;
        sine[i] = (signed char)(i < 128 ? v : -v);
    }
}

static void make_palette(void)
{
    int i;
    outp(0x3C8, 0);
    for (i = 0; i < 256; i++) {
        outp(0x3C9, (sine[i] + 128) >> 2);
        outp(0x3C9, (sine[(i + 85) & 255] + 128) >> 2);
        outp(0x3C9, (sine[(i + 170) & 255] + 128) >> 2);
    }
}

static void wait_retrace(void)
{
    while (inp(0x3DA) & 8) {}
    while (!(inp(0x3DA) & 8)) {}
}

static void plasma(unsigned char *buf, int t)
{
    int x, y;
    for (y = 0; y < HEIGHT; y++) {
        int fy = sine[(y * 2 + t) & 255] + sine[(y + t * 3) & 255];
        unsigned char *row = buf + y * WIDTH;
        for (x = 0; x < WIDTH; x++)
            row[x] = (unsigned char)(fy + sine[(x + t * 2) & 255] + sine[(x + y + t) & 255]);
    }
}

int main(void)
{
    unsigned char *buf = malloc(WIDTH * HEIGHT);
    char *world = malloc(4L * 1024 * 1024);   /* 4 MB: impossible in 16 bits */

    if (!buf || !world) {
        printf("Out of memory\n");
        return 1;
    }
    memset(world, 0, 4L * 1024 * 1024);
    make_sine();

    bios_keyboard = _dos_getvect(9);
    _dos_setvect(9, keyboard);

    video_mode(0x13);
    make_palette();
    while (!state.quit) {
        plasma(buf, state.frames);
        wait_retrace();
        memcpy(vga, buf, WIDTH * HEIGHT);
        state.frames++;
        while (kbhit()) getch();
    }

    _dos_setvect(9, bios_keyboard);
    video_mode(3);
    printf("Hello from 32 bits: %d frames, %d keys, 4 MB at %p\n", state.frames, state.keys, world);
    free(world);
    free(buf);
    return 0;
}
