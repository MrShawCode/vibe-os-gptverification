OUTPUT_ARCH(riscv)
ENTRY(_start)

SECTIONS
{
  . = 0x40000000;

  .text : ALIGN(4K) {
    *(.text.start)
    *(.text .text.*)
  }

  .rodata : ALIGN(16) {
    *(.rodata .rodata.*)
  }

  .data : ALIGN(16) {
    *(.data .data.*)
    *(.sdata .sdata.*)
  }

  .bss : ALIGN(16) {
    *(.sbss .sbss.*)
    *(.bss .bss.*)
    *(COMMON)
  }
}