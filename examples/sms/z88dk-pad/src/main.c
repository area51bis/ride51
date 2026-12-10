/* z88dk-pad: z88dk's classic library on the Master System, a cartridge:
 * its font as the tiles, text with printf, and pad 1 read each frame:
 * the directions and buttons held are shown, and a ball moves with them. */
#include <stdio.h>
#include <sms.h>

static unsigned char palette[] = { 0x10, 0x3F, 0x0F };   /* dark blue, white, yellow */

/* A ball, color 2 (plane 1): tile 255, after the font's (the classic library's sprites take
 * their tiles from 0000h, as the background). */
static unsigned char ball[] = {
    0x00, 0x3C, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00,
    0x00, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00,
    0x00, 0x7E, 0x00, 0x00, 0x00, 0x3C, 0x00, 0x00,
};

static const char *const NAMES[] = { "Up", "Down", "Left", "Right", "1", "2" };

int main(void)
{
    int x = 124, y = 92, i, pad;
    load_tiles(standard_font, 0, 255, 1);
    load_tiles(ball, 255, 1, 4);
    load_palette(palette, 0, 3);
    load_palette(palette, 16, 3);
    set_vdp_reg(VDP_REG_FLAGS1, VDP_REG_FLAGS1_SCREEN);
    gotoxy(2, 1);
    printf("Pad 1:");
    for (;;) {
        wait_vblank_noint();
        pad = read_joypad1();
        gotoxy(9, 1);
        for (i = 0; i < 6; i++) {
            printf("%s ", (pad & (1 << i)) ? NAMES[i] : "");
        }
        printf("          ");
        if ((pad & JOY_UP) && y > 0) y--;
        if ((pad & JOY_DOWN) && y < 184) y++;
        if ((pad & JOY_LEFT) && x > 0) x--;
        if ((pad & JOY_RIGHT) && x < 248) x++;
        set_sprite(0, x, y, 255);
    }
    return 0;
}
