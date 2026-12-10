/* A Master System cartridge with z88dk's classic library: its font loaded as
 * the tiles, two colors, the screen turned on, then printf. */
#include <stdio.h>
#include <sms.h>

static unsigned char palette[] = { 0x10, 0x3F };   /* dark blue, white */

int main(void)
{
    load_tiles(standard_font, 0, 255, 1);
    load_palette(palette, 0, 2);
    set_vdp_reg(VDP_REG_FLAGS1, VDP_REG_FLAGS1_SCREEN);
    printf("Hello, world!\n");
    for (;;) {
    }
    return 0;
}
