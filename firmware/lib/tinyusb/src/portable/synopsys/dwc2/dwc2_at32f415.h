/*
 * The MIT License (MIT)
 *
 * Copyright (c) 2026 OPENMPK3 contributors
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 *
 * This file is part of the TinyUSB stack.
 */

/* Artery AT32F415RBT7 (MPK mini mk3 PID 0x1049 units).
 *
 * The OTGFS block is a Synopsys DWC2-class full-speed core at 0x50000000 with 4 bidirectional
 * endpoints and 320 words (1280 bytes) of dedicated FIFO RAM; IRQ 67 (OTGFS1_IRQn).
 * The core is an older "OTG_FS" revision: GHWCFG/GSNPSID registers read as zero, which TinyUSB
 * already tolerates (it falls back to the self-clearing CSRST path and a FS-only device core). */

#ifndef DWC2_AT32F415_H_
#define DWC2_AT32F415_H_

#ifdef __cplusplus
extern "C" {
#endif

#include "at32f415.h"

#define DWC2_REG_BASE       0x50000000UL
#define DWC2_EP_MAX         4

static const dwc2_controller_t _dwc2_controller[] =
{
  { .reg_base = DWC2_REG_BASE, .irqnum = OTGFS1_IRQn, .ep_count = DWC2_EP_MAX, .ep_fifo_size = 1280 }
};

TU_ATTR_ALWAYS_INLINE
static inline void dwc2_dcd_int_enable(uint8_t rhport)
{
  NVIC_EnableIRQ((IRQn_Type)_dwc2_controller[rhport].irqnum);
}

TU_ATTR_ALWAYS_INLINE
static inline void dwc2_dcd_int_disable(uint8_t rhport)
{
  NVIC_DisableIRQ((IRQn_Type)_dwc2_controller[rhport].irqnum);
}

static inline void dwc2_remote_wakeup_delay(void)
{
  uint32_t count = SystemCoreClock / 1000;
  while (count--) __asm volatile ("nop");
}

/* GUSBCFG bit 30: force device mode (FDMOD). Not in TinyUSB's generic bit list. */
#define GUSBCFG_AT32_FDMOD   TU_BIT(30)

/* MCU specific PHY init, called BEFORE core reset. */
TU_ATTR_ALWAYS_INLINE
static inline void dwc2_phy_init(dwc2_regs_t * dwc2, uint8_t hs_phy_type)
{
  (void) hs_phy_type;
  dwc2->gusbcfg |= GUSBCFG_AT32_FDMOD;                 /* force device mode */
}

/* MCU specific PHY update, called AFTER init() and core reset. */
TU_ATTR_ALWAYS_INLINE
static inline void dwc2_phy_update(dwc2_regs_t * dwc2, uint8_t hs_phy_type)
{
  (void) hs_phy_type;
  dwc2->gusbcfg |= GUSBCFG_AT32_FDMOD;
  /* GCCFG: power up the transceiver (bit 16), mark A/B VBUS session valid (bits 18, 19) and ignore
   * VBUS detection (bit 21, AT32F415 revision C: the MPK board has no VBUS-sense net). */
  dwc2->stm32_gccfg |= STM32_GCCFG_PWRDWN | TU_BIT(18) | TU_BIT(19) | TU_BIT(21);
}

#ifdef __cplusplus
}
#endif

#endif /* DWC2_AT32F415_H_ */
