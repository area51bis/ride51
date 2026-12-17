/* z88dk-pad: z88dk's classic library on the Game Gear, a cartridge: its font
 * as the tiles, text with printf in the screen's 20 x 18 characters, the pad
 * read each frame (what is held shown, a ball moved with it) and Start (port
 * 00h) changing the background's color, one of 4096. */
#include <stdio.h>
#include <stdlib.h>
#include <sms.h>

#define START 0x80                 /* port 00h's bit 7, low while held */

/* A ball, color 2 (plane 1): tile 255, after the font's (the classic library's sprites take
 * their tiles from 0000h, as the background). */
static unsigned char ball[] = {
    0x00, 0x3C, 0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00,
    0x00, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00,
    0x00, 0x7E, 0x00, 0x00, 0x00, 0x3C, 0x00, 0x00,
};

static const char *const NAMES[] = { "U", "D", "L", "R", "1", "2" };

/* Palette entry `index` as `color` (0BGR, 4 bits each): a color a call, z88dk 2.5's
 * load_palette_gamegear loses its stack with more. */
static void set_color(int index, unsigned int color)
{
    load_palette_gamegear(&color, index, 1);
}

int main(void)
{
    int x = 124, y = 92, i, pad;
    unsigned int background = 0x0400;     /* dark blue */
    load_tiles(standard_font, 0, 255, 1);
    load_tiles(ball, 255, 1, 4);
    set_color(0, background);
    set_color(1, 0x0FFF);                 /* white */
    set_color(18, 0x00FF);                /* the ball: yellow */
    set_vdp_reg(VDP_REG_FLAGS1, VDP_REG_FLAGS1_SCREEN);
    printf("Pad:\n\nStart: the color");
    for (;;) {
        wait_vblank_noint();
        pad = read_joypad1();
        gotoxy(5, 0);
        for (i = 0; i < 6; i++) {
            printf("%s ", (pad & (1 << i)) ? NAMES[i] : " ");
        }
        if (!(inp(0x00) & START)) {
            background = (background + 0x0111) & 0x0FFF;
            set_color(0, background);
        }
        /* the screen: pixels 48-207, lines 24-167 of the VDP's 256 x 192 */
        if ((pad & JOY_UP) && y > 24) y--;
        if ((pad & JOY_DOWN) && y < 160) y++;
        if ((pad & JOY_LEFT) && x > 48) x--;
        if ((pad & JOY_RIGHT) && x < 200) x++;
        set_sprite(0, x, y, 255);
    }
    return 0;
}
