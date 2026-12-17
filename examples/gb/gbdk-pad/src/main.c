/* A sprite moved by the D-pad once a picture, in C with GBDK-2020: the pad read by a function
 * of pad.c, the sprite's position kept in a struct. */
#include <gb/gb.h>
#include <stdint.h>

#include "pad.h"

/* The sprite's tile: a ball, 2 bits a pixel (each row: its low bits, then its high bits). */
static const uint8_t BALL[16] = {
    0x3C, 0x3C, 0x7E, 0x42, 0xFF, 0x81, 0xFF, 0x81,
    0xFF, 0x81, 0xFF, 0x81, 0x7E, 0x42, 0x3C, 0x3C
};

struct position {
    uint8_t x, y;
};

struct position ball = { 84, 80 };

void main(void)
{
    set_sprite_data(0, 1, BALL);
    set_sprite_tile(0, 0);
    SHOW_SPRITES;
    for (;;) {
        move_ball(&ball.x, &ball.y);
        move_sprite(0, ball.x, ball.y);
        vsync();
    }
}
