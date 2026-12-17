/* A Commodore 64 program in C with cc65: its conio library writes on the screen. */
#include <conio.h>

int main(void)
{
    clrscr();
    cputsxy(14, 12, "Hello, world!");
    for (;;) {
    }
    return 0;
}
