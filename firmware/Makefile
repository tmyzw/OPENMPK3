# OPENMPK3 firmware build.
#
#   make                 STM32F070RB variant (USB PID 0x0049)  -> build/openmpk3_full.bin
#   make at32            AT32F415RBT7 variant (USB PID 0x1049) -> build_at32/openmpk3_full.bin
#   make test            host unit tests for core/
#   make clean
#
# CROSS defaults to arm-none-eabi-; point it at your toolchain, e.g.
#   make at32 CROSS=/opt/arm-gnu-toolchain/bin/arm-none-eabi-
TARGET  = openmpk3
CROSS  ?= arm-none-eabi-
CC      = $(CROSS)gcc
OBJCOPY = $(CROSS)objcopy
SIZE    = $(CROSS)size
TUSB    = lib/tinyusb/src
VERSION ?= 02.00

VARIANT ?= stm32f070

COMMON_SRCS = $(wildcard core/*.c) src/app.c src/gfx.c src/inputs.c src/main.c src/patterns.c src/settings.c \
              src/tempo.c src/ui.c src/usb_descriptors.c
TUSB_COMMON = $(TUSB)/tusb.c $(TUSB)/common/tusb_fifo.c $(TUSB)/device/usbd.c \
              $(TUSB)/device/usbd_control.c $(TUSB)/class/midi/midi_device.c

ifeq ($(VARIANT),at32f415)
  DEFS    = -DOPENMPK3_AT32F415 -DAT32F415RBT7
  CPU     = -mcpu=cortex-m4 -mthumb -mfloat-abi=soft
  BUILD  ?= build_at32
  SRCS    = $(COMMON_SRCS) $(wildcard src/at32/*.c) $(wildcard lib/at32f415/src/*.c) \
            $(TUSB_COMMON) $(TUSB)/portable/synopsys/dwc2/dcd_dwc2.c $(TUSB)/portable/synopsys/dwc2/dwc2_common.c
  INC     = -Isrc -Icore -I$(TUSB) -Ilib/at32f415 -Ilib/at32f415/inc -Ilib/at32f415/cmsis
  LD      = ld/app_at32f415.ld
  MKFLAGS = --variant at --stock stock/MPKmini3_v1.26_AT32F415_pid1049.bin
else
  DEFS    = -DSTM32F070xB
  CPU     = -mcpu=cortex-m0 -mthumb
  BUILD  ?= build
  SRCS    = $(COMMON_SRCS) src/board.c src/clock.c src/flash.c src/startup.c src/usb_glue.c \
            $(TUSB_COMMON) $(TUSB)/portable/st/stm32_fsdev/dcd_stm32_fsdev.c
  INC     = -Isrc -Icore -I$(TUSB) -Ilib/cmsis_device_f0/Include -Ilib/cmsis_core
  LD      = ld/app.ld
  MKFLAGS = --variant stm --stock stock/MPKmini3_v1.26_STM32F070_pid0049.bin
endif

OPTFLAGS ?= -Os
CFLAGS  = $(CPU) $(OPTFLAGS) $(EXTRA_CFLAGS) -g -std=gnu11 -Wall -Wextra -Wno-unused-parameter \
          -ffunction-sections -fdata-sections $(DEFS) -MMD -MP $(INC)
LDFLAGS = $(CPU) $(OPTFLAGS) -T $(LD) -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(TARGET).map \
          --specs=nano.specs --specs=nosys.specs -nostartfiles
OBJS    = $(patsubst %.c,$(BUILD)/%.o,$(SRCS))

all: $(BUILD)/$(TARGET)_full.bin

at32:
	$(MAKE) VARIANT=at32f415 BUILD=build_at32 all

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJS) $(LD)
	$(CC) $(LDFLAGS) $(OBJS) -o $@
	$(SIZE) $@

$(BUILD)/$(TARGET).bin: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@

$(BUILD)/$(TARGET)_full.bin: $(BUILD)/$(TARGET).bin ../tools/mkimage.py
	cd .. && python3 tools/mkimage.py firmware/$< firmware/$@ $(MKFLAGS) --version $(VERSION)

-include $(OBJS:.o=.d)

test:
	@mkdir -p $(BUILD)
	cc -std=c11 -Wall -Wextra -Icore test/test_core.c core/*.c -o $(BUILD)/test_core && $(BUILD)/test_core

clean:
	rm -rf build build_at32

.PHONY: all at32 test clean
