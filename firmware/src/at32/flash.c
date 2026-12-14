/* OPENMPK3 — AT32F415 internal flash helpers. Callers only pass addresses inside our data pages. */
#include "mcu.h"
#include "flash.h"
#include "layout.h"

static int guard(uint32_t addr)
{
    return addr >= PATTERN_FLASH_BASE && addr < APP_FLASH_END;
}

void flash_erase_page(uint32_t addr)
{
    if (!guard(addr)) return;
    __disable_irq();
    flash_unlock();
    flash_sector_erase(addr);
    flash_lock();
    __enable_irq();
}

void flash_program(uint32_t addr, const void *data, uint32_t len)
{
    if (!guard(addr) || !guard(addr + len - 1)) return;
    const uint8_t *s = data;
    __disable_irq();
    flash_unlock();
    for (uint32_t i = 0; i < len; i += 2) {
        uint16_t v = (uint16_t)(s[i] | ((i + 1 < len) ? s[i + 1] << 8 : 0xFF00));
        flash_halfword_program(addr + i, v);
    }
    flash_lock();
    __enable_irq();
}
