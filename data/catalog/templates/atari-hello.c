/* An Atari 8-bit program in C with cc65: its conio library writes on the screen. */
#include <conio.h>

int main(void)
{
    clrscr();
    cputsxy(13, 11, "Hello, world!");
    for (;;) {
    }
    return 0;
}
