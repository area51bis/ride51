#include <gb/gb.h>

#include "pad.h"

void move_ball(uint8_t *x, uint8_t *y)
{
    uint8_t keys = joypad();
    if (keys & J_LEFT) {
        (*x)--;
    }
    if (keys & J_RIGHT) {
        (*x)++;
    }
    if (keys & J_UP) {
        (*y)--;
    }
    if (keys & J_DOWN) {
        (*y)++;
    }
}
