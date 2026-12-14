/* OPENMPK3 — AT32F415 clock: 8 MHz HEXT / 2 * PLL12 = 48 MHz SYSCLK; USB clock = PLL/1 = 48 MHz. */
#include "mcu.h"
#include "board.h"

volatile uint32_t g_ms;
unsigned int SystemCoreClock = 8000000;
void SysTick_Handler(void) { g_ms++; }

static void clock_run_from_hick(void)
{
    /* Fallback for bring-up/diagnostics: HICK 8 MHz, no PLL/USB (the UI, LEDs and keys still work). */
    SystemCoreClock = 8000000;
    SysTick_Config(8000);
}

void clock_init(void)
{
    crm_reset();

    crm_clock_source_enable(CRM_CLOCK_SOURCE_HEXT, TRUE);
    uint32_t tries = 0;
    while (crm_hext_stable_wait() == ERROR) {
        if (++tries > 20) { clock_run_from_hick(); return; }   /* no crystal: keep the UI alive */
    }

    flash_psr_set(FLASH_WAIT_CYCLE_1);                       /* 33..64 MHz */

    crm_pll_config(CRM_PLL_SOURCE_HEXT_DIV, CRM_PLL_MULT_12); /* (8 MHz / 2) * 12 = 48 MHz */
    crm_clock_source_enable(CRM_CLOCK_SOURCE_PLL, TRUE);
    tries = 0;
    while (crm_flag_get(CRM_PLL_STABLE_FLAG) != SET) {
        if (++tries > 200000u) { clock_run_from_hick(); return; }
    }

    crm_ahb_div_set(CRM_AHB_DIV_1);
    crm_apb2_div_set(CRM_APB2_DIV_1);
    crm_apb1_div_set(CRM_APB1_DIV_1);

    crm_auto_step_mode_enable(TRUE);
    crm_sysclk_switch(CRM_SCLK_PLL);
    tries = 0;
    while (crm_sysclk_switch_status_get() != CRM_SCLK_PLL) {
        if (++tries > 200000u) { clock_run_from_hick(); return; }
    }
    crm_auto_step_mode_enable(FALSE);

    /* USB needs 48 MHz from the PLL (no divider) */
    crm_usb_clock_source_select(CRM_USB_CLOCK_SOURCE_PLL);
    crm_usb_clock_div_set(CRM_USB_DIV_1);

    SystemCoreClock = 48000000;
    SysTick_Config(48000);
}
