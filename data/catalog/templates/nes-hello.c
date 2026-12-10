/* A NES cartridge in C with cc65 (NROM): its conio library writes on the screen. */
#include <conio.h>
#include <nes.h>

void main(void)
{
    clrscr();
    cputsxy(9, 14, "Hello, world!");
    for (;;) {
        waitvsync();
    }
}
