/* Linker script of the application image on the nRF52840 demo.
 *
 * The image is the application region: flash from 0x26000 to 0xED000, and RAM from 0x20000008 to 0x20040000. The Nordic MBR and the
 * SoftDevice (or the UF2 bootloader) stay on the chip below 0x26000, and the region from 0xED000 to 0x100000 is left alone too. The
 * image's vector table is the first thing at 0x26000 (__isr_vector), which the port moves VTOR to at start.
 *
 * The MDK startup (gcc_startup_nrf52840.S) is linked in with __STARTUP_CLEAR_BSS, __STACK_SIZE and __HEAP_SIZE set by the CMake file. It
 * copies .data from flash and clears .bss, so the copy and clear ranges are the symbols below. This image has no .sdata, .tdata or
 * .fast, so those ranges are empty. */

ENTRY(Reset_Handler)

MEMORY
{
  FLASH (rx) : ORIGIN = 0x00026000, LENGTH = 0x000ED000 - 0x00026000
  RAM (rwx)  : ORIGIN = 0x20000008, LENGTH = 0x20040000 - 0x20000008
}

SECTIONS
{
  .isr_vector :
  {
    KEEP(*(.isr_vector))
    . = ALIGN(4);
  } > FLASH

  .text :
  {
    *(.text)
    *(.text*)
    *(.glue_7)
    *(.glue_7t)
    *(.eh_frame)
    KEEP(*(.init))
    KEEP(*(.fini))
    . = ALIGN(4);
  } > FLASH

  .rodata :
  {
    *(.rodata)
    *(.rodata*)
    . = ALIGN(4);
  } > FLASH

  .ARM.extab :
  {
    *(.ARM.extab* .gnu.linkonce.armextab.*)
  } > FLASH

  .ARM :
  {
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
  } > FLASH

  .preinit_array :
  {
    PROVIDE_HIDDEN(__preinit_array_start = .);
    KEEP(*(.preinit_array*))
    PROVIDE_HIDDEN(__preinit_array_end = .);
  } > FLASH

  .init_array :
  {
    PROVIDE_HIDDEN(__init_array_start = .);
    KEEP(*(SORT(.init_array.*)))
    KEEP(*(.init_array))
    PROVIDE_HIDDEN(__init_array_end = .);
  } > FLASH

  .fini_array :
  {
    PROVIDE_HIDDEN(__fini_array_start = .);
    KEEP(*(SORT(.fini_array.*)))
    KEEP(*(.fini_array))
    PROVIDE_HIDDEN(__fini_array_end = .);
  } > FLASH

  .data :
  {
    __data_start = .;
    *(.data)
    *(.data*)
    . = ALIGN(4);
    __data_end = .;
  } > RAM AT > FLASH

  __data_load_start = LOADADDR(.data);

  /* Empty ranges for the startup's copies of .sdata, .tdata and .fast. */
  __sdata_start = __data_end;
  __sdata_end = __data_end;
  __sdata_load_start = __data_load_start;
  __tdata_start = __data_end;
  __tdata_end = __data_end;
  __tdata_load_start = __data_load_start;
  __fast_start = __data_end;
  __fast_end = __data_end;
  __fast_load_start = __data_load_start;

  .bss (NOLOAD) :
  {
    __bss_start__ = .;
    *(.bss)
    *(.bss*)
    *(COMMON)
    . = ALIGN(4);
    __bss_end__ = .;
  } > RAM

  /* Empty ranges for the startup's clears of .tbss and .sbss. */
  __tbss_start__ = __bss_end__;
  __tbss_end__ = __bss_end__;
  __sbss_start__ = __bss_end__;
  __sbss_end__ = __bss_end__;

  /* The start of the heap for sbrk (newlib's nosys stub reads it). The heap is empty, so it is the end of .bss. */
  PROVIDE(end = __bss_end__);

  /* The stack and the heap of the MDK startup: its __StackTop is the top of the stack section. The heap is empty in this image. */
  .stack (NOLOAD) :
  {
    . = ALIGN(8);
    KEEP(*(.stack))
    . = ALIGN(8);
  } > RAM

  /* The startup calls newlib's _start, which loads the stack pointer from __stack. Without the symbol it uses its default 0x80000,
     which is flash on this chip. nrf52_common.ld provides it the same way. */
  PROVIDE(__stack = __StackTop);

  .heap (NOLOAD) :
  {
    KEEP(*(.heap))
  } > RAM

  /DISCARD/ :
  {
    *(.note.GNU-stack)
  }
}
