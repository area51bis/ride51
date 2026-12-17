/* Lines and a circle in the ZX81's and ZX80's block graphics (z88dk's
 * graphics.h: 64 x 48 points, each a quarter of a character), then a key
 * waited for (the ZX80 shows its screen only while it waits for one). */
#include <graphics.h>
#include <stdio.h>

int main(void)
{
    int x;
    clg();
    for (x = 0; x < 64; x += 8) {
        draw(x, 0, 63 - x, 47);
    }
    circle(32, 24, 20, 1);
    getchar();
    return 0;
}
