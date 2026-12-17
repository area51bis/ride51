/*
 * main.c - Color bars on the Mega Drive in C (RIDE51's example, GCC for the 68000).
 *
 * The VDP set up through its ports, plane B filled with a tile a bar wide, a color each;
 * once a frame the palette is turned a step, so the bars run across the screen, and the
 * first pad's Start stops them. The palette starts as a table with values (copied to the
 * RAM at the start); the steps' speed divides the frames, which needs GCC's runtime
 * library (libgcc) on a 68000.
 */
#include <stdint.h>

#define VDP_DATA     (*(volatile uint16_t *)0xc00000)
#define VDP_CONTROL  (*(volatile uint16_t *)0xc00004)
#define VDP_CONTROL_L (*(volatile uint32_t *)0xc00004)
#define PAD1_DATA    (*(volatile uint8_t *)0xa10003)
#define PAD1_CONTROL (*(volatile uint8_t *)0xa10009)

#define PLANE_B 0xe000u
#define BARS    15

volatile uint16_t frames;               /* counted by boot.s's vertical interrupt */

/* 0BGR, three bits each: palette 0's colors 1-15 */
static uint16_t colors[BARS] = {
    0x000e, 0x004e, 0x008e, 0x00ae, 0x00ee, 0x00e8, 0x00e0, 0x08e0,
    0x0ee0, 0x0e80, 0x0e00, 0x0e08, 0x0e0e, 0x080e, 0x0888
};

static const uint16_t vdp_registers[] = {
    0x8004, 0x8174, 0x8230, 0x8334, 0x8407, 0x857c, 0x8700, 0x8aff,
    0x8b00, 0x8c81, 0x8d3f, 0x8f02, 0x9001, 0x9100, 0x9200
};

static void vram_write(uint16_t address)
{
    VDP_CONTROL_L = 0x40000000ul | ((uint32_t)(address & 0x3fff) << 16) | (address >> 14);
}

static void cram_write(uint16_t address)
{
    VDP_CONTROL_L = 0xc0000000ul | ((uint32_t)address << 16);
}

/* Tiles 1-15, each filled with its own color. */
static void load_tiles(void)
{
    uint16_t tile, word;
    vram_write(32);
    for (tile = 1; tile <= BARS; tile++) {
        uint16_t pixels = (uint16_t)(tile * 0x1111u);
        for (word = 0; word < 16; word++) {
            VDP_DATA = pixels;
        }
    }
}

/* Plane B: columns of tiles, a bar every two columns, in turn. */
static void fill_plane(void)
{
    uint16_t row, column;
    vram_write(PLANE_B);
    for (row = 0; row < 32; row++) {
        for (column = 0; column < 64; column++) {
            VDP_DATA = (uint16_t)(1 + column / 2 % BARS);
        }
    }
}

static int start_held(void)
{
    PAD1_DATA = 0x00;                   /* TH low: Start and A */
    __asm__ volatile ("nop\n\tnop");
    return (PAD1_DATA & 0x20) == 0;
}

static void wait_frame(void)
{
    uint16_t now = frames;
    while (frames == now) {
    }
}

void main(void)
{
    uint32_t steps = 0, last = 0;
    unsigned i;

    for (i = 0; i < sizeof vdp_registers / sizeof vdp_registers[0]; i++) {
        VDP_CONTROL = vdp_registers[i];
    }
    load_tiles();
    fill_plane();
    PAD1_CONTROL = 0x40;
    __asm__ volatile ("move #0x2500,%sr");     /* the vertical interrupt let in */
    for (;;) {
        wait_frame();
        if (start_held()) {
            continue;
        }
        steps++;
        if (steps / 6 != last) {        /* a step every six frames: libgcc's division */
            uint16_t first = colors[0];
            last = steps / 6;
            for (i = 0; i < BARS - 1; i++) {
                colors[i] = colors[i + 1];
            }
            colors[BARS - 1] = first;
        }
        cram_write(2);                  /* colors 1-15 */
        for (i = 0; i < BARS; i++) {
            VDP_DATA = colors[i];
        }
    }
}
