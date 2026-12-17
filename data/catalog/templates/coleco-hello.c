/* A ColecoVision cartridge with z88dk's classic library: the screen cleared
 * (a form feed), then printf (its characters the BIOS's). */
#include <stdio.h>

int main(void)
{
    printf("\fHello, world!\n");
    for (;;) {
    }
}
