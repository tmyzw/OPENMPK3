/* OPENMPK3 — minimal AT32F415 device configuration (subset of Artery's at32f415_conf.h).
 * Only the peripheral drivers the port uses are enabled. */
#pragma once

#define HEXT_VALUE                       ((uint32_t)8000000)
#define HICK_VALUE                       ((uint32_t)8000000)
#define LEXT_VALUE                       ((uint32_t)32768)
#define HEXT_STARTUP_TIMEOUT             ((uint16_t)0x3000)
#define HICK_STARTUP_TIMEOUT             ((uint16_t)0x3000)
#define LEXT_STARTUP_TIMEOUT             ((uint16_t)0x3000)

#define CRM_MODULE_ENABLED
#define GPIO_MODULE_ENABLED
#define ADC_MODULE_ENABLED
#define SPI_MODULE_ENABLED
#define TMR_MODULE_ENABLED
#define DMA_MODULE_ENABLED
#define FLASH_MODULE_ENABLED
#define MISC_MODULE_ENABLED
#define DEBUG_MODULE_ENABLED

#include "at32f415.h"

#ifdef CRM_MODULE_ENABLED
#include "at32f415_crm.h"
#endif
#ifdef GPIO_MODULE_ENABLED
#include "at32f415_gpio.h"
#endif
#ifdef ADC_MODULE_ENABLED
#include "at32f415_adc.h"
#endif
#ifdef SPI_MODULE_ENABLED
#include "at32f415_spi.h"
#endif
#ifdef TMR_MODULE_ENABLED
#include "at32f415_tmr.h"
#endif
#ifdef DMA_MODULE_ENABLED
#include "at32f415_dma.h"
#endif
#ifdef FLASH_MODULE_ENABLED
#include "at32f415_flash.h"
#endif
#ifdef MISC_MODULE_ENABLED
#include "at32f415_misc.h"
#endif
#ifdef DEBUG_MODULE_ENABLED
#include "at32f415_debug.h"
#endif

