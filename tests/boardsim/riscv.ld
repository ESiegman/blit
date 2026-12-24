/* Where app.c goes on the RISC-V board (riscv.dts). */
ENTRY(reset)
SECTIONS {
    .text 0x20400000 : { KEEP(*(.first)) *(.text*) *(.rodata*) *(.srodata*) . = ALIGN(4); data_from = .; }
    .data 0x80000000 : AT(data_from) { data_start = .; *(.data*) *(.sdata*) . = ALIGN(4); data_end = .; }
    .bss : { bss_start = .; *(.bss*) *(.sbss*) . = ALIGN(4); bss_end = .; }
    .noinit (NOLOAD) : { *(.noinit*) }
}
