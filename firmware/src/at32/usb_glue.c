/* OPENMPK3 — AT32F415 TinyUSB glue: OTG FS clock/power, IRQ and time base. */
#include "mcu.h"
#include "at32f415_usb.h"
#include "tusb.h"
#include "board.h"

void OTGFS1_IRQHandler(void) { tud_int_handler(0); }
uint32_t tusb_time_millis_api(void) { return g_ms; }

void usb_init(void)
{
    crm_periph_clock_enable(CRM_OTGFS1_PERIPH_CLOCK, TRUE);
    crm_usb_clock_source_select(CRM_USB_CLOCK_SOURCE_PLL);
    crm_usb_clock_div_set(CRM_USB_DIV_1);                 /* 48 MHz PLL / 1 */

    /* bus-powered device: power up the transceiver and treat VBUS as internally valid.
     * The MPK board (like the STM32F0 build) has no VBUS-sense net on PA9, so VBUSIG must be set on
     * AT32F415 revision C parts. */
    OTG1_GLOBAL->gccfg_bit.pwrdown = TRUE;
    OTG1_GLOBAL->gccfg_bit.avalidsesen = TRUE;
    OTG1_GLOBAL->gccfg_bit.bvalidsesen = TRUE;
    OTG1_GLOBAL->gccfg_bit.vbusig = TRUE;

    nvic_irq_enable(OTGFS1_IRQn, 0, 0);
    tusb_rhport_init_t dev = { .role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_AUTO };
    tusb_init(0, &dev);
}
