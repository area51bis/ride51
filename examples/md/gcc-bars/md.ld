/* md.ld - where GNU ld places a Mega Drive program (RIDE51's template): the code and its
 * constants in the cartridge's ROM from 000000h (the vectors and the header first: the
 * section .text.boot), the variables in the work RAM from FF0000h; the variables with
 * values (.data) are kept in the ROM after the code, for the program's start to copy. */
OUTPUT_ARCH(m68k)
ENTRY(_start)

MEMORY
{
    rom (rx)  : ORIGIN = 0x000000, LENGTH = 0x400000
    ram (rwx) : ORIGIN = 0xff0000, LENGTH = 0x010000
}

SECTIONS
{
    .text :
    {
        KEEP(*(.text.boot))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(2);
    } > rom

    .data :
    {
        __data_start = .;
        *(.data .data.*)
        . = ALIGN(2);
        __data_end = .;
    } > ram AT > rom
    __data_load = LOADADDR(.data);

    .bss (NOLOAD) :
    {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(2);
        __bss_end = .;
    } > ram

    __rom_end = __data_load + SIZEOF(.data);
}
