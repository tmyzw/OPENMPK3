/* OPENMPK3 — MCU selection. Pick the device header for the build variant. */
#pragma once

#if defined(OPENMPK3_AT32F415)
/* Artery AT32F415RBT7 (Cortex-M4F, 128 KiB flash, 32 KiB SRAM). PID 0x1049 units. */
#include "at32f415_conf.h"
#else
/* ST STM32F070RB (Cortex-M0, 128 KiB flash, 16 KiB SRAM). PID 0x0049 units. */
#ifndef STM32F070xB
#define STM32F070xB
#endif
#include "stm32f0xx.h"
#endif
