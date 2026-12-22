/* A RISC-V soft core on an FPGA: its program in block RAM, its data in DRAM. */
OUTPUT_ARCH( "riscv" )
ENTRY( _start )

MEMORY
{
  BRAM (rx)  : org = 0x00000000, len = 32K
  DRAM (rwx) : org = 0x40000000, len = 4M   /* the first 4 MB */
}

REGION_ALIAS("REGION_TEXT", BRAM);
REGION_ALIAS("REGION_DATA", DRAM);

PHDRS
{
  text PT_LOAD;
  data PT_LOAD;
}

__stack_size = DEFINED(__stack_size) ? __stack_size : 2K;
PROVIDE(__heap_size = 0x1000);

SECTIONS
{
  .init : ALIGN(4)
  {
    KEEP (*(SORT_NONE(.init)))
  } >REGION_TEXT :text =0x00000013

  .text : { *(.text .text.*) *(.rodata .rodata.* .srodata .srodata.*) } >REGION_TEXT :text
  . = ALIGN(16);

  .data : {
    __data_begin = .;
    *(.data .data.*)
    . = ALIGN(8);
    PROVIDE( __global_pointer$ = . + 0x800 );
    *(.sdata .sdata.*)
    __data_stop = .;
  } >REGION_DATA AT>REGION_TEXT :data
  __data_source = LOADADDR(.data);
  .bss (NOLOAD) : { *(.sbss*) *(.bss .bss.*) *(COMMON) } >REGION_DATA :data
  .stack (NOLOAD) : ALIGN(16) { . += 2K; PROVIDE(_sp = .); } >REGION_DATA :data
  PROVIDE(end = _sp);
}
