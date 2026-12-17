/* z88dk-keys: z88dk's classic library on the SG-1000 and the SC-3000, a
 * cartridge: text with printf in the screen's 32 x 24 characters, the first
 * joystick read each frame (what is held shown, a star moved with it) and, on
 * the SC-3000, the key pressed. */
#include <stdio.h>
#include <conio.h>
#include <games.h>
#include <input.h>
#include <stdlib.h>

static const char *const NAMES[] = { "R", "L", "D", "U", "1", "2" };

int main(void)
{
    int x = 15, y = 12, i, pad, key;
    outp(0xDF, 0x92);   /* the 8255: A and B in, C out (the row), as BASIC sets it */
    printf("\f");
    gotoxy(0, 0);
    printf("Joystick:");
    gotoxy(0, 2);
    printf("Key:");
    for (;;) {
        pad = joystick(1);
        gotoxy(10, 0);
        for (i = 0; i < 6; i++) {
            printf("%s ", (pad & (1 << i)) ? NAMES[i] : " ");
        }
        key = in_Inkey();
        gotoxy(5, 2);
        printf("%c", key >= 32 && key < 127 ? key : ' ');
        gotoxy(x, y);
        printf(" ");
        if ((pad & MOVE_UP) && y > 4) y--;
        if ((pad & MOVE_DOWN) && y < 23) y++;
        if ((pad & MOVE_LEFT) && x > 0) x--;
        if ((pad & MOVE_RIGHT) && x < 31) x++;
        gotoxy(x, y);
        printf("*");
    }
}
