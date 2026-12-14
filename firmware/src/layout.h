/* OPENMPK3 — flash layout constants that differ between the two MPK mini mk3 hardware variants.
 *
 * STM32F070 variant (PID 0x0049), Akai bootloader 0x0000-0x7FFF:
 *   0x08008000-0x08014FFF  app (52 KiB)
 *   0x08015000-0x0801DFFF  9 pattern slots (P1..P8 + undo), 4 KiB each
 *   0x0801E800-0x0801F7FF  settings
 *
 * AT32F415 variant (PID 0x1049), Akai bootloader 0x0000-0x9FFF:
 *   0x0800A000-0x08016FFF  app (52 KiB)
 *   0x08017000-0x0801EFFF  P1..P8 pattern slots, 4 KiB each (the undo slot lives in RAM)
 *   0x0801F000-0x0801F7FF  settings (one 2 KiB sector)
 *   0x0801F800-0x0801FFFF  image tail / Akai settings page (never written by the app)
 */
#pragma once

#if defined(OPENMPK3_AT32F415)
#define PATTERN_FLASH_BASE  0x08017000u
#define SETTINGS_FLASH_ADDR 0x0801F000u
#else
#define PATTERN_FLASH_BASE  0x08015000u
#define SETTINGS_FLASH_ADDR 0x0801E800u
#endif

#define IMAGE_TAIL_ADDR     0x0801FFF0u
#define APP_FLASH_END       0x0801F800u
