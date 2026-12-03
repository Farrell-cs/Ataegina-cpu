ENTRY(_start)

MEMORY
{
    /* Low DDR3 region reserved for ARM PS daemon (RISC-V uses 0x10000000+) */
    PS_RAM (rwx) : ORIGIN = 0x00100000, LENGTH = 64K
}

SECTIONS
{
    .text : ALIGN(4) {
        KEEP(*(.text.init))
        *(.text*)
    } > PS_RAM

    .rodata : ALIGN(4) {
        *(.rodata*)
    } > PS_RAM

    .data : ALIGN(4) {
        *(.data*)
    } > PS_RAM

    .bss (NOLOAD) : ALIGN(4) {
        _bss_start = .;
        *(.bss*)
        *(COMMON)
        _bss_end = .;
    } > PS_RAM

    _stack_top = ORIGIN(PS_RAM) + LENGTH(PS_RAM) - 16;

    /DISCARD/ : {
        *(.note*)
        *(.comment)
        *(.ARM.attributes)
    }
}
