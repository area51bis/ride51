/*
 * emu/c64/c64_color.c - The palette (see c64_color.h).
 */
#include "emu/c64/c64_color.h"

/* black, white, red, cyan, purple, green, blue, yellow; orange, brown, light red, dark grey,
 * grey, light green, light blue, light grey */
const uint32_t C64_PALETTE[C64_COLORS] = {
    0x000000u, 0xFFFFFFu, 0x68372Bu, 0x70A4B2u, 0x6F3D86u, 0x588D43u, 0x352879u, 0xB8C76Fu,
    0x6F4F25u, 0x433900u, 0x9A6759u, 0x444444u, 0x6C6C6Cu, 0x9AD284u, 0x6C5EB5u, 0x959595u,
};
