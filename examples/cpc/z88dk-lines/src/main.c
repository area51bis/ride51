/* z88dk-lines: z88dk's classic library on the CPC: lines and a circle
 * with <graphics.h>, text with printf; a key draws them again in the
 * other ink. */
#include <graphics.h>
#include <stdio.h>
#include <conio.h>

static void picture(void)
{
    int i;
    clg();
    for (i = 0; i < 16; i++) {
        draw(0, i * 12, 319, 191 - i * 12);
    }
    circle(160, 96, 60, 1);
    printf("z88dk on the CPC\n");
}

int main(void)
{
    for (;;) {
        picture();
        getch();
    }
    return 0;
}
