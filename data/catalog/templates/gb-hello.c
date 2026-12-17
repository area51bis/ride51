/* A Game Boy cartridge in C with GBDK-2020: its printf writes on the screen with its font. */
#include <gb/gb.h>
#include <stdio.h>

void main(void)
{
    printf("\n\n\n\n\n\n\n    Hello, world!");
    for (;;) {
        vsync();
    }
}
