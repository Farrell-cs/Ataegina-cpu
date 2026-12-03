.section .text.init, "ax"
.global _start
.arm

_start:
    /* Mask IRQ/FIQ */
    cpsid if

    /* Ensure MMU (bit 0) and D-Cache (bit 2) are disabled so DDR3 mailbox
     * writes at 0x10FF0000 hit physical RAM immediately for the RISC-V PL core */
    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #0x00000005
    mcr p15, 0, r0, c1, c0, 0
    dsb
    isb

    /* Set stack pointer */
    ldr sp, =_stack_top

    /* Zero .bss */
    ldr r0, =_bss_start
    ldr r1, =_bss_end
    mov r2, #0
1:
    cmp r0, r1
    strlo r2, [r0], #4
    blo 1b

    bl main

2:
    b 2b
