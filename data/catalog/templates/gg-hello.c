/* A Game Gear cartridge with z88dk's classic library: its font loaded as the
 * tiles, two colors (12 bits each), the screen turned on, then printf: the
 * console is the screen's 20 x 18 characters. */
#include <stdio.h>
#include <sms.h>

static unsigned int background = 0x0400;   /* dark blue: 0BGR */
static unsigned int ink = 0x0FFF;          /* white */

int main(void)
{
    load_tiles(standard_font, 0, 255, 1);
    /* a color a call: z88dk 2.5's load_palette_gamegear loses its stack with more */
    load_palette_gamegear(&background, 0, 1);
    load_palette_gamegear(&ink, 1, 1);
    set_vdp_reg(VDP_REG_FLAGS1, VDP_REG_FLAGS1_SCREEN);
    printf("Hello, world!\n");
    for (;;) {
    }
    return 0;
}
