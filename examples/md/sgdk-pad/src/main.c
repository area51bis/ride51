/*
 * main.c - A ball moved by the first pad, with SGDK (RIDE51's example).
 *
 * The ball is a sprite of 2 x 2 tiles made here; A, B and C change the background's color;
 * the pad's buttons held are written on the screen. SGDK brings the start (its boot) and
 * the text's font.
 */
#include <genesis.h>

#define BALL_TILE TILE_USER_INDEX
#define BALL_SIZE 16
#define SCREEN_W  320
#define SCREEN_H  224

/* The ball's four tiles (top left, bottom left, top right, bottom right: a sprite's tiles
 * go down its columns), 4 bits a pixel, colors of palette 1. */
static const u32 BALL[4 * 8] = {
    0x00000111, 0x00011222, 0x00122222, 0x01222233, 0x01222333, 0x12222333, 0x12222233,
    0x12222222,
    0x12222222, 0x12222222, 0x01222222, 0x01222222, 0x00122222, 0x00011222, 0x00000111,
    0x00000000,
    0x11100000, 0x22211000, 0x22222100, 0x22222210, 0x22222210, 0x22222221, 0x22222221,
    0x22222221,
    0x22222221, 0x22222221, 0x22222210, 0x22222210, 0x22222100, 0x22211000, 0x11100000,
    0x00000000,
};

static const struct {
    u16         button;
    const char *name;
} BUTTONS[] = {
    { BUTTON_UP, "UP" }, { BUTTON_DOWN, "DOWN" }, { BUTTON_LEFT, "LEFT" },
    { BUTTON_RIGHT, "RIGHT" }, { BUTTON_A, "A" }, { BUTTON_B, "B" }, { BUTTON_C, "C" },
    { BUTTON_START, "START" },
};

/* The background's color by the buttons: A red, B green, C white; none blue. */
static u16 background(u16 pad)
{
    return (pad & BUTTON_A) ? RGB24_TO_VDPCOLOR(0xe00000)
         : (pad & BUTTON_B) ? RGB24_TO_VDPCOLOR(0x00e000)
         : (pad & BUTTON_C) ? RGB24_TO_VDPCOLOR(0xe0e0e0)
                            : RGB24_TO_VDPCOLOR(0x000060);
}

/* The buttons held, as words on line 3. */
static void showButtons(u16 pad)
{
    char line[40] = "";
    for (u16 i = 0; i < sizeof BUTTONS / sizeof BUTTONS[0]; i++) {
        if (pad & BUTTONS[i].button) {
            strcat(line, BUTTONS[i].name);
            strcat(line, " ");
        }
    }
    VDP_clearText(0, 3, 40);
    VDP_drawText(line, 2, 3);
}

int main(bool hardReset)
{
    s16 x = (SCREEN_W - BALL_SIZE) / 2, y = (SCREEN_H - BALL_SIZE) / 2;
    u16 last = 0xffff;
    VDP_loadTileData(BALL, BALL_TILE, 4, DMA);
    PAL_setColor(PAL1 * 16 + 1, RGB24_TO_VDPCOLOR(0x602000));
    PAL_setColor(PAL1 * 16 + 2, RGB24_TO_VDPCOLOR(0xe0a000));
    PAL_setColor(PAL1 * 16 + 3, RGB24_TO_VDPCOLOR(0xffffe0));
    VDP_drawText("SGDK PAD", 16, 1);
    while (TRUE) {
        u16 pad = JOY_readJoypad(JOY_1);
        x += (pad & BUTTON_RIGHT) ? 2 : (pad & BUTTON_LEFT) ? -2 : 0;
        y += (pad & BUTTON_DOWN) ? 2 : (pad & BUTTON_UP) ? -2 : 0;
        x = x < 0 ? 0 : x > SCREEN_W - BALL_SIZE ? SCREEN_W - BALL_SIZE : x;
        y = y < 0 ? 0 : y > SCREEN_H - BALL_SIZE ? SCREEN_H - BALL_SIZE : y;
        VDP_setSpriteFull(0, x, y, SPRITE_SIZE(2, 2),
                          TILE_ATTR_FULL(PAL1, TRUE, FALSE, FALSE, BALL_TILE), 0);
        VDP_updateSprites(1, DMA_QUEUE);
        PAL_setColor(0, background(pad));
        if (pad != last) {
            showButtons(pad);
            last = pad;
        }
        SYS_doVBlankProcess();
    }
    return 0;
}
