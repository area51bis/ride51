/* A ZX81 or ZX80 program with z88dk's classic library: printf, then a key
 * waited for (the ROM's report as the program ends clears a ZX80's screen;
 * the ZX80 shows it only while it waits for a key). */
#include <stdio.h>

int main(void)
{
    printf("HELLO, WORLD\n");
    getchar();
    return 0;
}
