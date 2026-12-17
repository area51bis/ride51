/* An SG-1000 cartridge (it runs on the SC-3000 too) with z88dk's classic
 * library: the screen cleared (a form feed), then printf. */
#include <stdio.h>

int main(void)
{
    printf("\fHello, world!\n");
    for (;;) {
    }
}
