MEMORY {
  FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 4K
  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 2K
}
SECTIONS {
  .text : { *(.text*) *(.rodata*) } > FLASH
  .data : { *(.data*) } > RAM AT> FLASH
  .bss : { *(.bss*) } > RAM
  .heap (NOLOAD) : { . = ORIGIN(RAM) + LENGTH(RAM); } > RAM
}
