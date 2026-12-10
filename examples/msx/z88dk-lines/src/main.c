/* z88dk-lines: z88dk's classic library on the MSX, a cartridge: lines
 * and a circle with <graphics.h> on SCREEN 2; a key draws them again
 * the other way. */
#include <graphics.h>
#include <conio.h>
#include <msx.h>

static void picture(int turned)
{
    int i;
    clg();
    for (i = 0; i < 16; i++) {
        if (turned) {
            draw(i * 16, 0, 255 - i * 16, 191);
        } else {
            draw(0, i * 12, 255, 191 - i * 12);
        }
    }
    circle(128, 96, 60, 1);
}

int main(void)
{
    int turned = 0;
    msx_set_mode(mode_2);
    for (;;) {
        picture(turned);
        getch();
        turned = !turned;
    }
    return 0;
}
