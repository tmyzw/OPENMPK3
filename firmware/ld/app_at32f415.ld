/* OPENMPK3 application linker script — AT32F415RBT7 variant (PID 0x1049).
 * 0x08000000-0x08004FFF  Akai AT bootloader (never touched)
 * 0x08005000-0x08009FFF  staged copy of the bootloader (must equal stock in every image)
 * 0x0800A000-0x08016FFF  OPENMPK3 application (52 KiB)
 * 0x08017000-0x0801EFFF  P1-P8 pattern slots, 4 KiB each (undo slot is RAM-backed)
 * 0x0801F000-0x0801F7FF  settings (2 KiB sector)
 * 0x0801F800-0x0801FFFF  image tail (VID/PID/version/checksum at 0x0801FFF0)
 * RAM 0x20000000-0x20007FFF (32 KiB); the vector table stays in flash (Cortex-M4 VTOR). */
MEMORY
{
  FLASH (rx)  : ORIGIN = 0x0800A000, LENGTH = 0xD000
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 32K
}
__patterns_start = 0x08017000;
__settings_start = 0x0801F000;
__settings_end   = 0x0801F800;
_estack = ORIGIN(RAM) + LENGTH(RAM);
PROVIDE(end = _ebss);

ENTRY(Reset_Handler)
SECTIONS
{
  .isr_vector : { . = ALIGN(4); KEEP(*(.isr_vector)); . = ALIGN(4); } > FLASH
  .text : { *(.text*) *(.rodata*) KEEP(*(.init)) KEEP(*(.fini)) . = ALIGN(4); } > FLASH
  .ARM.exidx : { *(.ARM.exidx*) } > FLASH
  _sidata = LOADADDR(.data);
  .data : { . = ALIGN(4); _sdata = .; *(.data*) *(.ramfunc*) . = ALIGN(4); _edata = .; } > RAM AT > FLASH
  .bss (NOLOAD) : { . = ALIGN(4); _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > RAM
  ._stack (NOLOAD) : { . = ALIGN(8); . = . + 0x800; } > RAM
}
