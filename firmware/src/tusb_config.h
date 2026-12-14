#pragma once
#if defined(OPENMPK3_AT32F415)
#define CFG_TUSB_MCU            OPT_MCU_AT32F415
#else
#define CFG_TUSB_MCU            OPT_MCU_STM32F0
#endif
#define CFG_TUSB_OS             OPT_OS_NONE
#define CFG_TUD_ENABLED         1
#define CFG_TUD_ENDPOINT0_SIZE  64
#define CFG_TUD_MIDI            1
#define CFG_TUD_MIDI_RX_BUFSIZE 128
#define CFG_TUD_MIDI_TX_BUFSIZE 256
#define CFG_TUD_CDC 0
#define CFG_TUD_MSC 0
#define CFG_TUD_HID 0
#define CFG_TUD_VENDOR 0
