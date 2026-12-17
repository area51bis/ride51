/* The C64's joystick in port 2 with cc65: C shows which directions and the button are held, a
 * function in assembler (joy.s, ca65) reads them, the border flashing while it is pressed. */
#include <conio.h>

/* Port 2's lines, one per bit, 1 when held: Up (bit 0), Down, Left, Right, Fire. */
unsigned char read_joystick(void);

static const char *const NAMES[5] = { "Up", "Down", "Left", "Right", "Fire" };

int main(void)
{
    unsigned char joy, last = 0xFF, i;
    clrscr();
    cputsxy(6, 3, "Move the joystick in port 2");
    for (;;) {
        joy = read_joystick();
        if (joy != last) {
            last = joy;
            bordercolor((joy & 0x10) ? COLOR_RED : COLOR_LIGHTBLUE);
            for (i = 0; i < 5; ++i) {
                gotoxy(14, 7 + i);
                cprintf("%-5s %s", NAMES[i], (joy >> i) & 1 ? "held" : "    ");
            }
        }
    }
    return 0;
}
