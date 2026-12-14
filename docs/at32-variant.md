# AT32F415 variant (USB PID 0x1049)

Besides the STM32F070RB units (PID **0x0049**), some MPK mini mk3 units use an Artery **AT32F415RBT7**
(PID **0x1049**). Both enumerate as VID `0x09E8` and speak the same HID update protocol
([update-protocol.md](update-protocol.md)); only the flash layout differs.

| | `stm` (STM32F070RB) | `at` (AT32F415RBT7) |
|---|---|---|
| USB PID | `0x0049` | `0x1049` |
| Bootloader (never written by the updater) | `0x0000-0x3FFF` (16 KiB) | `0x0000-0x4FFF` (20 KiB) |
| Staged bootloader copy (written by the updater) | `0x4000-0x7FFF` | `0x5000-0x9FFF` |
| Application base | `0x08008000` | `0x0800A000` |
| OPENMPK3 app region | `0x08008000-0x08014FFF` (52 KiB) | `0x0800A000-0x08016FFF` (52 KiB) |
| OPENMPK3 pattern slots | `0x08015000-0x0801DFFF` (9 x 4 KiB) | `0x08017000-0x0801EFFF` (P1-P8, 4 KiB each; undo slot is RAM-backed) |
| OPENMPK3 settings | `0x0801E800-0x0801F7FF` | `0x0801F000-0x0801F7FF` |
| Stock image (updater v1.26) | `stock/MPKmini3_v1.26_STM32F070_pid0049.bin` | `stock/MPKmini3_v1.26_AT32F415_pid1049.bin` |
| Stock image SHA-256 | `2c006142134bcc66116f25f04c091f4c62e2b97984beecfdbffc8a93db602a19` | `b2a8c30125d8d93fae59b8726140c8887ca806c16808f8cbdb753813e91b7392` |
| Bootloader SHA-256 | `f5503cee0bc42c1412fddca36198f8b9736d09a60ee5a41ace3ee1a270cb8c38` | `5ff9b25d5ba43de4218503346668937289f06abb7c9a97dc82d66cecdb8d01d6` |

The constants live in [`tools/mpk_variants.py`](../tools/mpk_variants.py). Both stock images are 128 KiB and
end with the same 16-byte tail at `0x1FFF0`: VID (BE), PID (BE), `FF 09` (settings layout), version (2 bytes),
padding, and a big-endian 16-bit byte-sum checksum of bytes `0x00000-0x1FFFD` at `0x1FFFE`.

## Flashing

The tools detect the variant on their own (from the device PID, and from a full image's tail):

```bash
python3 tools/get_stock_firmware.py                 # downloads both stock images (or use --app/--zip)
python3 tools/mpk_flash.py probe                    # prints mode, variant and PID
python3 tools/mpk_flash.py flash IMAGE.bin          # dry run: validate image + check device
python3 tools/mpk_flash.py flash IMAGE.bin --write  # flash (same protocol for both variants)
python3 tools/mpk_flash.py flash stock/MPKmini3_v1.26_AT32F415_pid1049.bin --write   # back to stock
```

`flash` refuses an image whose variant does not match the connected device.

## Building an image

```bash
# AT32F415 variant (this repository's AT port)
make -C firmware at32 CROSS=/path/to/arm-none-eabi-
# -> firmware/build_at32/openmpk3_full.bin (a full 128 KiB image, stock/ is used automatically)

# STM32F070 variant (unchanged)
make -C firmware
# -> firmware/build/openmpk3_full.bin
```

The AT port (`firmware/src/at32/`, `firmware/lib/at32f415/`) uses Artery's AT32F415 register headers plus
TinyUSB's DWC2 device driver (`dwc2_at32f415.h`); the application code itself is shared between the variants.

The build copies the bootloader and its staged copy from the matching stock image, puts the app at the
variant's base, keeps the stock tail (so VID/PID stay correct) and writes the version + checksum. It refuses
an app whose vector table (SP, reset handler) does not fit the variant's app region, or whose bootloader area
is not bit-identical to Akai's stock image. `--variant` defaults to `stm` for the existing STM build.

## Unknowns

- The wire protocol for the AT32 bootloader was not disassembled; it is assumed identical because both stock
  update packages use the same updater app and the same command/ACK bytes. No AT32 hardware was available to
  verify this. The first hardware flash should be treated as unverified.
- OPENMPK3's 48 KiB AT application limit (`0x0800A000-0x08015FFF`) is a layout choice, not something measured
  from the stock image: Akai's own AT32 application extends past `0x08016000` (its reset handler is at
  `0x08018A69`), so the flasher's vector-table check intentionally accepts reset addresses up to `0x0801FFFF`
  to keep Akai's stock image flashable for recovery.

## Board bring-up notes (hardware-verified)

These are the AT32-specific details that differed from the STM32F070 build; all were verified on a real
PID `0x1049` unit.

- **JTAG vs LEDs.** The LED shift registers are clocked from PB3 (clock), PB5 (data), PB4 (latch). On the
  AT32F415 those pins are JTAG pins (JTDO/NJTRST), so the boot code sets the SWJ configuration to
  *SWD only* (`IOMUX->remap_bit.swjtag_conf = 2`, plus the `SWJTAG_MUX_010` remap) before using them.
  On the STM32F070 they are ordinary GPIOs. The LED chain itself is driven by a small GPIO bit-bang
  (`led_byte()`), not by SPI1: the AT32 SPI1 pin remap did not work reliably here and the bit-bang needs
  no IOMUX/AF configuration.
- **OLED.** SSD1306 on SPI2 (PB13=SCK, PB15=MOSI, PB12=CS, PB14=DC, PB10=RESET), mode 0, MSB first, ~6 MHz,
  half-duplex TX. Like the STM32 build, the 512-byte frame is sent to **both** halves of the controller RAM
  (1024 bytes per refresh) because this 128x32 glass shows only one half. Sending a single 512-byte frame
  leaves the visible half untouched (the bootloader still draws because it never sets a page window).
  All SPI waits are timeout-bounded so a stuck bus can never freeze the main loop.
- **Flash.** AT32F415 has **1 KiB sectors** (not 2 KiB): `FLASH_PAGE = 0x400`, and a 4 KiB pattern slot
  erases four sectors. Flash mapping used by this port:
  `0x0800A000-0x08016FFF` app (52 KiB) · `0x08017000-0x0801EFFF` P1-P8 pattern slots · `0x0801F000-0x0801F7FF`
  settings (one sector) · `0x0801F800-0x0801FFFF` Akai per-unit header/image tail. Settings survive a power
  cycle (verified) and the pattern slots use the same code as the STM32 build.
- **Undo slot.** There is no room for the ninth (undo) 4 KiB slot, so on this variant the undo buffer lives
  in RAM: undo still works across pattern switches inside a session, but not across a power cycle.
- **ADC.** The 4051 mux is sampled on explicit per-mux ADC blocks (3 conversion cycles, the first one
  settling) at 12 MHz ADCCLK, instead of a free-running continuous scan. Without this the knob readings
  jumped every block and K5 (MIDI channel) appeared to change by itself.
- **USB.** TinyUSB's DWC2 device driver drives the AT32 OTG-FS core (0x50000000, 4 endpoints, 320-word
  FIFO). The PHY init forces device mode, powers the transceiver and sets `VBUSIG` (the MPK has no
  VBUS-sense net on PA9). The port is `firmware/lib/tinyusb/src/portable/synopsys/dwc2/dwc2_at32f415.h`
  plus a `OPT_MCU_AT32F415` entry in TinyUSB's MCU tables. Enumerates as `09e8:1049`, product "OPENMPK3",
  bcdDevice 3.00 (the stock firmware uses the same PID and bcdDevice 0x0200).
