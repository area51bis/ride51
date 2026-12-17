/* A SNES cartridge in C with PVSnesLib: its console writes on background 0 with the
 * library's font. hdr.asm, beside the project, is the cartridge's map and header. */
#include <snes.h>

int main(void)
{
    consoleInitDefaultText(0);         /* the font's palette 0 */
    bgSetGfxPtr(0, 0x3000);            /* where the console puts its tiles and map */
    bgSetMapPtr(0, 0x6800, SC_32x32);
    setMode(BG_MODE1, 0);
    bgSetDisable(1);
    bgSetDisable(2);
    consoleDrawText(9, 14, "Hello, world!");
    setScreenOn();
    for (;;) {
        WaitForVBlank();
    }
    return 0;
}
