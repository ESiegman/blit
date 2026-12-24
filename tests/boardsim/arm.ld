/* Where app.c goes on the Arm board (arm.dts). */
ENTRY(start)
SECTIONS {
    .text 0x08000000 : { KEEP(*(.first)) *(.text*) *(.rodata*) *(.srodata*) . = ALIGN(4); data_from = .; }
    .data 0x20000000 : AT(data_from) { data_start = .; *(.data*) *(.sdata*) . = ALIGN(4); data_end = .; }
    .bss : { bss_start = .; *(.bss*) *(.sbss*) . = ALIGN(4); bss_end = .; }
    .noinit (NOLOAD) : { *(.noinit*) }
}
