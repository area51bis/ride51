/* VGA routines for mode 13h */
#include <conio.h>
#include <i86.h>

#include "vga.h"

static unsigned char palette[256][3];
static unsigned char __far *vram = (unsigned char __far *)MK_FP(0xA000, 0);

/* sets the video mode through the BIOS: inline assembly that uses the
 * C parameter directly */
void video_mode(unsigned char mode)
{
    _asm {
        mov     al, mode
        xor     ah, ah
        int     10h
    }
}

void wait_retrace(void)
{
    while (inp(0x3DA) & 8)
        ;
    while (!(inp(0x3DA) & 8))
        ;
}

void make_palette(void)
{
    int i;
    for (i = 0; i < 256; i++) {
        palette[i][0] = (unsigned char)(i >> 2);
        palette[i][1] = (unsigned char)((i * 2) & 63);
        palette[i][2] = (unsigned char)(63 - (i >> 2));
    }
    outp(0x3C8, TEXT_COLOR); /* text color: white */
    outp(0x3C9, 63);
    outp(0x3C9, 63);
    outp(0x3C9, 63);
}

void rotate_palette(unsigned char phase)
{
    int i;
    outp(0x3C8, 1);
    for (i = 1; i < 255; i++) {
        unsigned char c = (unsigned char)(i + phase);
        outp(0x3C9, palette[c][0]);
        outp(0x3C9, palette[c][1]);
        outp(0x3C9, palette[c][2]);
    }
}

void draw_background(void)
{
    unsigned x, y;
    for (y = 0; y < 200; y++)
        for (x = 0; x < 320; x++)
            vram[y * 320 + x] = (unsigned char)((x + y) / 2 % 254 + 1);
}

void write_text(int row, int column, const char *text, unsigned char color)
{
    union REGS r;
    r.h.ah = 2; /* cursor position */
    r.h.bh = 0;
    r.h.dh = (unsigned char)row;
    r.h.dl = (unsigned char)column;
    int86(0x10, &r, &r);
    while (*text) {
        r.h.ah = 0x0E; /* teletype */
        r.h.al = *text++;
        r.h.bl = color;
        int86(0x10, &r, &r);
    }
}
