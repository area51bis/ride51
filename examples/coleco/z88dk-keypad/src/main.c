/* z88dk-keypad: z88dk's classic library on the ColecoVision, a cartridge:
 * text with printf in the screen's 32 x 24 characters, the first controller
 * read each frame (its stick and buttons shown, a star moved with the stick)
 * and the key held on its keypad. */
#include <stdio.h>
#include <conio.h>
#include <games.h>

static const char *const NAMES[] = { "R", "L", "D", "U", "F", "F2" };

int main(void)
{
    int x = 15, y = 12, i, pad, key;
    printf("\f");
    gotoxy(0, 0);
    printf("Controller:");
    gotoxy(0, 2);
    printf("Keypad:");
    for (;;) {
        pad = joystick(1);
        key = joystick(3) >> 8;   /* the keypad's key, as a character (0: none) */
        gotoxy(12, 0);
        for (i = 0; i < 6; i++) {
            printf("%s ", (pad & (1 << i)) ? NAMES[i] : " ");
        }
        gotoxy(8, 2);
        printf("%c", key != 0 ? key : ' ');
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
