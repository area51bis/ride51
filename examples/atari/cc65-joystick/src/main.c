/* The Atari's joystick 1 with cc65: C shows which directions and the trigger are held, a
 * function in assembler (joy.s, ca65) reads them, the border red while the trigger is held. */
#include <atari.h>
#include <conio.h>

/* Joystick 1's lines, one per bit, 1 when held: Up (bit 0), Down, Left, Right, Trigger. */
unsigned char read_joystick(void);

static const char *const NAMES[5] = { "Up", "Down", "Left", "Right", "Trigger" };

int main(void)
{
    unsigned char joy, last = 0xFF, i;
    clrscr();
    cputsxy(8, 3, "Move joystick 1");
    for (;;) {
        joy = read_joystick();
        if (joy != last) {
            last = joy;
            OS.color4 = (joy & 0x10) ? 0x34 : 0x00;     /* the border: red, or black */
            for (i = 0; i < 5; ++i) {
                gotoxy(14, 7 + i);
                cprintf("%-7s %s", NAMES[i], (joy >> i) & 1 ? "held" : "    ");
            }
        }
    }
    return 0;
}
