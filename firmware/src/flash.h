/* OPENMPK3 — internal flash helpers (2 KiB pages). Only our own data pages are ever touched. */
#pragma once
#include <stdint.h>
#if defined(OPENMPK3_AT32F415)
#define FLASH_PAGE 0x400u      /* AT32F415: 1 KiB sectors */
#else
#define FLASH_PAGE 0x800u      /* STM32F070: 2 KiB pages */
#endif
void flash_erase_page(uint32_t addr);
void flash_program(uint32_t addr, const void *data, uint32_t len);   /* len rounded up to 2 bytes */
