/* Both boards': where their memories are is given on the command line. */
MEMORY {
    flash (rx) : ORIGIN = FLASH, LENGTH = 128K
    ram (rwx) : ORIGIN = RAM, LENGTH = 16K
}
SECTIONS {
    .text : { KEEP(*(.vectors)) *(.text*) *(.rodata*) *(.srodata*) . = ALIGN(4); } > flash
    data_from = LOADADDR(.data);
    .data : { data_at = .; *(.data*) __global_pointer$ = . + 0x400; *(.sdata*) . = ALIGN(4); data_end = .; } > ram AT > flash
    .bss (NOLOAD) : { . = ALIGN(4); bss_at = .; *(.sbss*) *(.bss*) *(COMMON) . = ALIGN(4); bss_end = .; } > ram
    stack_top = ORIGIN(ram) + LENGTH(ram);
    /DISCARD/ : { *(.ARM.exidx*) *(.eh_frame*) *(.comment) *(.riscv.attributes) }
}
