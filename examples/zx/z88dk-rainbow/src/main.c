/* ---------------------------------------------------------------
 *  z88dk-rainbow — C for the Spectrum with z88dk (sccz80, classic
 *  library)
 *  Diagonal colour bands in the attributes that move one cell each
 *  frame, the border following them, and a line of text printed
 *  through the ROM. Any key stops the bands; another starts them.
 * --------------------------------------------------------------- */
#include <input.h>
#include <intrinsic.h>
#include <stdio.h>
#include <stdlib.h>

#define ATTRS ((unsigned char *)0x5800)   /* 24 rows of 32 cells */
#define ROWS 24
#define COLUMNS 32

/* The paper colours of the bands, bright, the darkest left out. */
static const unsigned char BANDS[] = { 1, 2, 3, 4, 5, 6, 7, 6, 5, 4, 3, 2 };

static unsigned char frame;

/* Paints every cell but the text's row: its band is its diagonal plus the frame. */
static void paint(void)
{
    unsigned char *cell = ATTRS;
    unsigned char row, column, band;
    for (row = 0; row < ROWS; row++) {
        for (column = 0; column < COLUMNS; column++, cell++) {
            if (row == 11) {
                continue;
            }
            band = (unsigned char)((row + column + frame) % sizeof(BANDS));
            *cell = (unsigned char)(0x40 | (BANDS[band] << 3));
        }
    }
    outp(0xFE, BANDS[frame % sizeof(BANDS)]);
}

/* Waits for the key held now to be let go. */
static void release(void)
{
    while (in_Inkey() != 0) {
        intrinsic_halt();
    }
}

int main(void)
{
    unsigned char moving = 1;
    printf("\x16\x0b\x06" "Hello from z88dk!");   /* AT 11,6 */
    for (;;) {
        intrinsic_halt();                          /* a frame: 50 a second */
        if (in_Inkey() != 0) {
            moving = !moving;
            release();
        }
        if (moving) {
            frame++;
            paint();
        }
    }
    return 0;
}
