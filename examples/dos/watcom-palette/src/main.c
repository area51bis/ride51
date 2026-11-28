/* ---------------------------------------------------------------
 *  watcom-palette — C for MS-DOS in real mode with Open Watcom
 *  Mode 13h, palette rotation synchronized with the vertical retrace
 *  and Borland-style inline assembly. ESC to quit.
 * --------------------------------------------------------------- */
#include <conio.h>
#include <i86.h>
#include <stdio.h>

#include "vga.h"

#define ESC 27

int main(void)
{
    unsigned char phase = 0;
    int key = 0;

    video_mode(0x13);
    make_palette();
    draw_background();
    write_text(12, 10, "Hello from C and RIDE51!", TEXT_COLOR);

    while (key != ESC) {
        wait_retrace();
        rotate_palette(phase);
        phase++;
        if (kbhit())
            key = getch();
    }

    video_mode(3);
    printf("See you soon.\n");
    return 0;
}
