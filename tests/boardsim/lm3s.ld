/* Where thermo.c goes on the LM3S6965 (lm3s.dts). */
ENTRY(start)
SECTIONS {
    .text 0x00000000 : { KEEP(*(.first)) *(.text*) *(.rodata*) }
}
