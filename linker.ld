OUTPUT_ARCH(riscv)
ENTRY(_start)

SECTIONS
{
  . = 0x80200000;

  .text : ALIGN(4K) {
    __text_start = .;
    KEEP(*(.text.entry))
    . = ALIGN(4);
    KEEP(*(.text.trap))
    *(.text .text.*)
    . = ALIGN(4K);
    __text_end = .;
  }

  .rodata : ALIGN(4K) {
    __rodata_start = .;
    *(.rodata .rodata.*)
    . = ALIGN(4K);
    __rodata_end = .;
  }

  .data : ALIGN(4K) {
    __data_start = .;
    *(.data .data.*)
    *(.sdata .sdata.*)
    . = ALIGN(4K);
    __data_end = .;
  }

  .bss : ALIGN(4K) {
    __bss_start = .;
    *(.sbss .sbss.*)
    *(.bss .bss.*)
    *(COMMON)
    . = ALIGN(4K);
    __bss_end = .;
  }

  . = ALIGN(4K);
  __kernel_end = .;
}