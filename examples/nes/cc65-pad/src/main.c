/* The NES's first pad with cc65: C shows which buttons are held, a function in assembler
 * (pad.s, ca65) reads them. */
#include <conio.h>
#include <nes.h>

/* The pad's buttons, one per bit: Right (bit 0), Left, Down, Up, Start, Select, B, A. */
unsigned char read_pad(void);

static const char *const NAMES[8] = { "Right", "Left", "Down", "Up", "Start", "Select", "B",
                                      "A" };

void main(void)
{
    unsigned char pad, last = 0xFF, i;
    clrscr();
    cputsxy(4, 3, "Press the pad's buttons");
    for (;;) {
        waitvsync();
        pad = read_pad();
        if (pad != last) {
            last = pad;
            for (i = 0; i < 8; ++i) {
                gotoxy(8, 7 + i);
                cprintf("%-6s %s", NAMES[i], (pad >> i) & 1 ? "held" : "    ");
            }
        }
    }
}
