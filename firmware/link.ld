/* The top 52KB of flash is where futel keeps patterns, so it's left alone. */
MEMORY { FLASH (rx) : ORIGIN = 0, LENGTH = 204K   RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 32K }
__stack_top = 0x20008000;
SECTIONS {
  .text : {
    KEEP(*(.vectors))
    . = 0x100;
    KEEP(*(.fwinfo))
    *(.text*) *(.rodata*)
    . = ALIGN(4);
  } > FLASH
  /* What the screen app reads, and it looks at 0x20000000. main() clears it. */
  .view (NOLOAD) : { __view_start = .; KEEP(*(.view)) . = ALIGN(4); __view_end = .; } > RAM
  ASSERT(__view_start == 0x20000000, "the view has moved")
  .data : { __data_start = .; *(.data*) . = ALIGN(4); __data_end = .; } > RAM AT > FLASH
  /* The DMA's tables have to be at a multiple of 512, and what it doesn't use of them is put to use */
  .tables (NOLOAD) : {
    __bss_start = .;
    *(.gap2) . = ALIGN(512);
    __tables = .;
    KEEP(*(.dma0)) *(.gap0) . = __tables + 256;
    KEEP(*(.dma1)) *(.gap1) . = __tables + 512;
  } > RAM
  ASSERT(__tables == 0x20000200, "there's room wasted before the tables")
  __data_from = LOADADDR(.data);
  __image_end = LOADADDR(.data) + SIZEOF(.data);
  .bss (NOLOAD) : { *(.bss*) *(COMMON) . = ALIGN(4); __bss_end = .; } > RAM
  /* What starting again leaves alone: see sleep.c */
  .keep (NOLOAD) : { KEEP(*(.kept)) __keep_end = .; } > RAM
  ASSERT(__stack_top - __keep_end >= 2560, "less than 2.5KB left for the stack: the most it's been seen to use is 1.7")
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.ARM.attributes) *(.comment) }
}
