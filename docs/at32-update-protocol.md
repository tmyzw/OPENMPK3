> Static analysis of the Akai MPK mini mk3 **AT32** bootloader and updater. Nothing was sent to a device and the
> updater app was never run. This document is the AT32 counterpart of [update-protocol.md](update-protocol.md)
> (STM32F070, PID 0x0049). Read that one for the shared protocol; this one states exactly what the AT32 build
> does differently and why it is safe (or not) to re-flash.

# Akai MPK mini mk3 (AT32F415RBT7, PID 0x1049): firmware update protocol

Sources:

- Device image: the updater's `AT.bin`, 131072 bytes, SHA-256
  `b2a8c30125d8d93fae59b8726140c8887ca806c16808f8cbdb753813e91b7392`
  (`MPKmini3_Updater_v1.26.app/Contents/Resources/AT.bin`).
- Thumb disassembly of the bootloader (`0x08000000-0x08004FFF`), the staged copy (`0x08005000-0x08009FFF`,
  byte-identical to it) and the application (`0x0800A000-0x0801FFFF`), done with a capstone recursive-descent
  disassembler that resolves PC-relative literal pools.
- The updater XML `AT.xml` (`vid 0x09e8`, `pid 0x1049`, `binStart 0`, `size 0x20000`, `mcuStart 0`,
  `vidAddr 0x1FFF0`, `pidAddr 0x1FFF2`, `verAddr 0x1FFF6`, `verLen 2`, `checksumAddr 0x1FFFE`,
  timeout 3000 ms, retryCount 3, blockCount 64).
- The macOS `Updater` binary (x86_64, symbols present: `UpdaterDlg::Update`, `UpdaterDlg::Connect`,
  `UpdaterDlg::VerifyBinAT`, `UpdaterDlg::VerifyBinSTM`, `CHIDDevice::send/receive`). **One** binary and one
  `UpdaterDlg::Update` drive both variants; only `AT.xml`/`STM.xml` and the verify function differ.

All addresses are absolute (`0x08xxxxxx`). File offset in `AT.bin` = address − `0x08000000`; the staged copy is
the same code at file offset + `0x5000`, so every bootloader address below also appears at `addr + 0x5000`.

---

## 0. Summary

| Item | Finding |
|---|---|
| MCU | Artery AT32F415RBT7, Cortex-M4, 128 KiB flash at 0x08000000 (128 × 1 KiB sectors), 32 KiB SRAM at 0x20000000. |
| Memory layout | **0x00000-0x04FFF bootloader (20 KiB)**; **0x05000-0x09FFF staged copy of the bootloader (20 KiB)**; **0x0A000-0x1FFFF application (88 KiB)**; last 2 KiB sector pair 0x1F800-0x1FFFF = per-unit header + settings + version + VID/PID tail. |
| Transport | USB HID, interface 0, usage page 0xFFA0 / usage 0x01, 32-byte reports, **no report ID**, interrupt IN EP 0x81 / OUT EP 0x01, 32 bytes, interval 1 ms. Stop-and-wait: the device ring is 4 reports deep with no flow control. |
| Enumeration | VID **0x09E8**, PID **0x1049** in both bootloader and application mode (single VID/PID in `AT.xml`; both images contain a USB descriptor template set with the same VID/PID and the same product strings). You cannot tell the modes apart from the descriptors. |
| Command set | `C1` erase, `C2` write 16 bytes, `C3` finish/reset, `C4` get version. `C0` and anything else is silently ignored (no reply). |
| Packet layout | **Identical to the STM variant**: `55 4F Cx` + big-endian 32-bit offset at bytes 3..6 + ignored 16-bit counter at 7..8 + 16 data bytes at 9..24 + big-endian 16-bit additive checksum at 30..31. |
| C1 erase range | `0x08005000` .. `0x0801F7FF`, **106 sectors of 0x400 bytes**, step 0x400. The live bootloader (`0x08000000-0x08004FFF`) is never erased. |
| C2 write boundary | Addresses `< 0x08005000` are acknowledged (`F2`) but **not written**. Addresses `>= 0x08020000` get status `0x00` and write nothing. `0x08005000-0x0801F7FF` are programmed immediately; `0x0801F800-0x0801FFFF` go to a RAM staging page and are committed by the C2 packet at offset `0x1FFF0`. |
| Statuses the bootloader sends | `F1` (C1), `F2` (C2 ack), `F3` (C3), `F4` + version bytes (C4), `E2` (C2 checksum error only), `0x00` (C2 addr >= 0x08020000). **No `E1`, `E3`, `E4` from the bootloader.** Unlike the STM build it does **not** report erase/program failures. |
| Mode discrimination | Bootloader `main`: after 200 ms, if flash byte `0x0801FFF6 == 0xFF` **or** `0x0801FFF7 == 0xFF` → update mode; else if GPIOC pins PC8 and PC11 both read low (BANK + PROG SELECT held) → update mode; else jump to `*(uint32_t*)0x0800A004`. Host detection: `C4` → `55 49 F4 vH vL` (bootloader) vs `55 49 E4 00 00` (application). |
| Version bytes | `0x0801FFF6`, `0x0801FFF7` (v1.26 = `01 26`). Any value `0xFF` forces update mode; both are reported by C4 and displayed by C3. |
| Safety | The bootloader is **never** written/erased by the USB protocol → an interrupted or bad application flash is always recoverable over USB (button combo at power-up), **except** the app-side self-copy of the staged copy, which is described in §7. Flashing the official `AT.bin` is safe: `[0x0000:0x5000) == [0x5000:0xA000)` and both markers are `0x04`. |
| Checksum at 0x1FFFE | Plain big-endian add-with-carry-free byte sum of `0x00000-0x1FFFD` (`0xE2FF` for stock v1.26). **The device never reads it**; only the host/`AT.xml` cares. |

---

## 1. Image and memory layout

`AT.bin` is a flat 128 KiB image programmed 1:1 at `0x08000000`. The bootloader occupies 20 KiB, and the image
contains a **second, byte-identical copy of it at `0x08005000`** (the staged copy that the application can apply
over the live bootloader):

```
sha256(AT.bin[0x0000:0x5000]) == sha256(AT.bin[0x5000:0xA000])
                              == 5ff9b25d5ba43de4218503346668937289f06abb7c9a97dc82d66cecdb8d01d6
AT.bin[0x0000:0x5000] == AT.bin[0x5000:0xA000]     (True, byte-for-byte)
```

| Address range | Size | Content |
|---|---|---|
| `0x08000000-0x08004FFF` | 20 KiB (sectors 0-19) | **Live bootloader.** Vector table at 0x08000000: SP `0x20002748`, reset `0x0800436D` (Thumb, → 0x0800436C). |
| `0x08005000-0x08009FFF` | 20 KiB (sectors 20-39) | **Staged copy of the bootloader.** Byte-identical in the stock image. Erased and host-writable; applied by the app at boot under the condition in §7. |
| `0x0800A000-0x0801F7FF` | 86 KiB (sectors 40-125) | **Application.** Vector table at 0x0800A000: SP `0x20004B70`, reset `0x08018A69` (→ 0x08018A68). |
| `0x0801F800-0x0801F81F` | 32 B | Per-unit 32-byte header, preserved across updates (`"A00000000000001\0"` twice in stock). |
| `0x0801F820-0x0801FFEF` | 2000 B | Settings/knob/default data; preserved if the layout byte is unchanged. |
| `0x0801FFF0-0x0801FFF5` | 6 B | `09 E8` (VID 0x09E8) `10 49` (PID 0x1049) `FF` `09` (layout byte). |
| `0x0801FFF6-0x0801FFF7` | 2 B | Version `01 26`. |
| `0x0801FFF8-0x0801FFFD` | 6 B | `FF` padding. |
| `0x0801FFFE-0x0801FFFF` | 2 B | Big-endian checksum `E2 FF` (sum of bytes `0x00000-0x1FFFD`) — ignored by the device. |

Tail dump of stock v1.26 (file offset = address − 0x08000000):

```
0x1FFF0: 09 e8 10 49 ff 09 01 26 ff ff ff ff ff ff e2 ff
```

The application region is only 88 KiB; everything from `0x0800A000` up to `0x0801FFFF` is erased by C1
(except the last 2 KiB) and rewritten from the image.

The application moves its own vector table at startup: `main` at `0x080180D4` calls
`NVIC_SetVectorTable(0x08000000, 0x0000A000)` (`0x080139EC`) → `SCB->VTOR = 0x0800A000` before it uses
interrupts.

---

## 2. Transport and USB identity

Both images use the Artery USB stack. Relevant bootloader code:

- **USB init** `0x08002C7C` (called from `main` at `0x08004034` with the handle/descriptor structures
  `0x2000019C`, `0x2000012C`, `0x20000014`, `0x2000017C`).
- **HID class init** `0x080036AC`: opens EP `0x81` (IN) and EP `0x01` (OUT) with packet length `0x20` (32).
- **Device/config/string descriptor getters** `0x080036FE`, and the HID class setup handler `0x08003728`
  (it serves only GET_DESCRIPTOR `0x21`/`0x22`: report descriptor max `0x34` bytes from `0x200000C8`, HID
  descriptor max 9 bytes from `0x20000052`), `0x0800378A` (config desc: length `0x85`, RAM pointer
  `0x20000040`), `0x08004098` (device desc: length `0x12`, RAM pointer `0x20000148`), string getters
  `0x080040AC`/`0x080040C2`/`0x080040EA`/`0x08004100` (ASCII in flash: `"MPK mini 3"` @`0x0800437C`,
  `"AKAI"` @`0x080043C0`, `"Device Configuration"` @`0x0800431C`, `"Device Interface"` @`0x08004348`,
  converted to UTF-16LE at runtime by `0x08002840`), and a serial-number builder `0x08004116` from the UID
  at `0x1FFFF7E8/7EA/7EC`.
- **HID report descriptor** answers `wLength = 0x34` (52) for descriptor type `0x22`; the descriptor itself is
  built in RAM at `0x200000C8`. The report descriptor begins `06 A0 FF 09 01 A1 01` (Usage Page 0xFFA0,
  Usage 1) and declares 32 × 8-bit Input + 32 × 8-bit Output — i.e. **32-byte reports, no report IDs**, matching
  the STM variant's HID interface.

The device descriptor/string data is assembled in RAM at startup (RAM getters above); the raw byte templates
live in the bootloader's initialized-data area `0x080044C4-0x080045FF` (and in the app at `0x08018F30-0x08019070`).
Those areas are written in an Artery-specific encoded/packed layout rather than as a plain descriptor array
(VID/PID appear as the raw pair `E8 09 49 10` at `0x080045D6` in the bootloader and `0x080190AE` in the app).
The full descriptor byte layout was not decoded; see §12.

Functional consequences that matter for a flasher:

- The HID interface is usage page `0xFFA0`, usage `0x01`, interface 0, with **interrupt IN EP 0x81 and
  interrupt OUT EP 0x01, 32-byte packets, no report ID** (same as the STM variant).
- On macOS the updater sends with `IOHIDDeviceSetReport(kIOHIDReportTypeOutput, reportID 0, buf, 32)`
  (`CHIDDevice::send`, 0x100004B80); on Windows it is a 33-byte `WriteFile` (report ID 0 prepended).
  `CHIDDevice::receive` (0x1000049B0) is an input-report callback queue.
- The bootloader sends a reply only while the USB device is in the CONFIGURED state: `USBD_HID_Send`
  `0x080037DC` first checks `USBD_Handle.state == 3` (`[0x2000019C+0x112]`), otherwise it drops the reply.
- Receive path (`0x080037A6`, EP1 OUT callback): increments the 16-bit write index at `0x2000173E` by 0x20,
  wraps at `0x80`, and re-arms EP1 OUT into `ring[0x20001630 + wr]`. The ring is **4 × 32 bytes**
  (`0x20001630-0x200016AF`), and there is **no overflow check and no flow control**. Reports are consumed by
  the polled function `0x08002F74` (called from the main loop), using the read index `0x2000173C` and advancing
  it by 0x20 (mod 0x80) at the end.
  => The host **must use stop-and-wait**: one 32-byte command, wait for its reply, then send the next.

---

## 3. Packet format (byte-level)

Every packet is exactly 32 bytes.

- Host → device: `55 4F` + command.
- Device → host: `55 49` + status.

For every accepted packet (header `55 4F` present) the device zeroes its 32-byte reply buffer (`0x200016F0`), then writes `55 49` and the status. Packets without the header are dropped silently.
Bytes not listed are 0x00. The host compares the first 4 reply bytes as a little-endian dword (e.g. an `F1`
reply is `55 49 F1 00` → `0x00F14955`), so byte 3 must be 0 except in the C4 reply, which carries the version.

Command dispatch is inside the polled HID OUT function `0x08002F74` (file 0x2F74):

```
0x08002FA6  ldrb r0,[pkt]     ; pkt = ring + rd_idx
0x08002FAA  cmp  r0,#0x55     ; 'U' else drop silently
0x08002FB0  ldrb r0,[pkt,#1]
0x08002FB4  cmp  r0,#0x4F     ; 'O' else drop silently
0x08002FBA.. zero reply[0..31] @0x200016F0
0x08002FDE  reply[0]=0x55 ; reply[1]=0x49
0x08002FEA  ldrb r0,[pkt,#2]  ; command
0x08002FEE  cmp  r0,#0xC0  -> no reply (ignored)
0x08002FF2  blo  -> no reply (ignored)
0x08002FF6  cmp  r0,#0xC2  -> C2 handler
0x08002FFA  blo  -> C1 handler
0x08002FFC  cmp  r0,#0xC4  -> C4 handler
0x08003002  blo  -> C3 handler
0x08003006  b    -> no reply (ignored)
```

`C0`, `C1`-`C4` only; anything else (including `C0`) is dropped without a reply.

### Command packets

```
off  0  1  2   3   4   5   6    7   8    9 ....... 24   25..29  30  31
     55 4F Cx  A3  A2  A1  A0   S1  S0   D0 ....... D15   00..   CH  CL
```

- `A3..A0`: **big-endian** 32-bit offset. Device (`0x0800307E-0x0800309E`):
  `addr = 0x08000000 | (pkt[3]<<24 | pkt[4]<<16 | pkt[5]<<8 | pkt[6])`.
  Because of the OR, a host may also send an absolute `0x0800xxxx` value; `AT.xml` uses offsets
  (`mcuStartAddr = 0`), i.e. the updater sends `0x00000..0x1FFF0`.
- `S1 S0`: 16-bit counter written by the updater. **Never read by the device** — bytes 7 and 8 are not
  referenced anywhere in the bootloader.
- `D0..D15`: 16 data bytes in memory order. The device packs them into four **little-endian** words
  (`0x08003104-0x0800313A`).
- `CH CL`: **big-endian** 16-bit additive checksum of `D0..D15` only. Device (`0x080030CA-0x08003102`):
  sums the 16 bytes into 16 bits, compares with `(pkt[30]<<8)|pkt[31]`.

### Reply packets

```
off  0  1  2     3      4    5..31
     55 49 ST  (C4 only) (C4 only)  00...
```

The 32-byte reply is always sent with `USBD_HID_Send(0x81, reply, 32)`.

---

## 4. Command handlers

All handler addresses below are in the live bootloader (`0x0800xxxx`); the same code is duplicated at +0x5000.

### C4: get version / mode probe — `0x08003350`

```
0x08003350  movs r0,#0xF4 ; reply[2] = F4
0x08003356  ldr  r0,=0x0801FFF6 ; ldrb -> reply[3]
0x0800335E  ldr  r0,=0x0801FFF7 ; ldrb -> reply[4]
0x08003366  send 32 bytes
```

```
TX: 55 4F C4 00 ...
RX (bootloader): 55 49 F4 VH VL 00 ...      VH,VL = flash[0x0801FFF6], flash[0x0801FFF7]  (v1.26 -> 01 26)
RX (application): 55 49 E4 00 00 00 ...     (app HID handler, see §6)
```

The updater's `UpdaterDlg::Connect` (0x10000DD40) sends exactly this and treats `E4` as "cannot enter upgrade
mode" and `F4` as success, reading the version from bytes 3..(3+verLen).

### C1: start (erase) — `0x0800300A`

```
0x0800300A  clear display
0x08003010  display "Upgrade"/"Upgrade - Start"
0x08003022  *(uint8_t*)0x20001742 = flash[0x0801FFF5]      ; save old layout byte (no reader found)
0x0800302E  FLASH unlock                                    ; 0x0800348C
0x08003032  FLASH_STS = 0x34                                ; write-1-to-clear flags, 0x080035F6
0x08003038  sb = 0x08005000                                 ; literal @file 0x33AC
0x0800303C  r0 = 0x0801F800                                 ; literal @file 0x33B0
0x08003040  loop: cmp sb, r0 ; bhs done
0x08003044      erase_sector(sb)                            ; 0x080034AC
0x0800304A      FLASH_STS = 0x34
0x08003050      sb += 0x400
0x08003054      b loop
0x08003056  FLASH lock                                      ; 0x0800349E
0x0800305A  reply[2] = 0xF1 ; send 32
0x0800306A  display "Upgrade - Processing"
```

Exact range: `addr = 0x08005000; addr < 0x0801F800; addr += 0x400` →
**sectors 20..125 (0x08005000-0x0801F7FF), 106 sectors of 1 KiB**. It does **not** erase
`0x08000000-0x08004FFF` (bootloader) and does **not** erase `0x0801F800-0x0801FFFF` (last 2 sectors).

The return status of `erase_sector` is **ignored**: C1 always replies `F1`, even if a sector erase failed.
(STM build sends `E2` then `F1` on erase failure; the AT build has no such path.)

Erase timing: 106 sector erases, roughly 2-5 s total (1 KiB AT32F415 sector erase). The `AT.xml` timeout is
still 3000 ms, which is marginal; use 10-15 s.

### C2: write 16 bytes — `0x0800307E`

Address decode and protection (`0x0800307E-0x080030C8`):

| Condition (on `addr = 0x08000000 | offset`) | Action | Reply status |
|---|---|---|---|
| `addr < 0x08005000` (`0x080030A0-0x080030B6`) | **nothing written** | `F2` |
| `addr >= 0x08020000` (`0x080030B8-0x080030C8`) | nothing | `0x00` (reply buffer is still zeroed) |
| checksum mismatch (`0x08003100`) | nothing | `E2` |
| `0x08005000 <= addr < 0x0801F800` (`0x0800313C`) | unlock, clear flags, program 4 words, lock | `F2` |
| `0x0801F800 <= addr < 0x0801FFF0` (`0x0800317E`) | copy 16 bytes into RAM staging page, no flash write | `F2` |
| `addr == 0x0801FFF0` (`0x080031B2`) | commit the staged last page, then reply | `F2` |

Flash programming for `0x08005000 <= addr < 0x0801F800` (`0x08003144-0x0800317C`):

```
unlock; FLASH_STS=0x34
for i in 0..3:  program_word(addr, word[i]); FLASH_STS=0x34; addr += 4
lock
reply F2
```

`program_word` is `0x0800355A`: bounds-check, `FLASH_CTRL |= 1` (PG), `*(uint32_t*)addr = word`, poll status,
`FLASH_CTRL &= ~1`. Its return status is **ignored** — unlike the STM build, an AT32 program error does **not**
produce `E2`; C2 replies `F2` regardless. A flasher therefore cannot rely on the device to detect a failed
program; the only integrity signals are the per-packet checksum and the final C4 version.

Staging for `0x0801F800 <= addr < 0x0801FFF0` (`0x08003182-0x080031B0`):

```
base = 0x20000C30                              ; literal @file 0x33BC (staging page, 0x800 bytes)
sb   = base + addr - 0x0801F800                ; compiler uses the constant 0xF7FE0800 == -(0x0801F800)
for i in 0..3:  *(uint32_t*)(sb + 4*i) = word[i]
```

So packet offset `0x1F800` maps to `staging[0x000]`, packet `0x1FFF0` maps to `staging[0x7F0..0x7FF]`.
Staging RAM is **not initialised by C1**; only the packets the host sent fill it.

**Last-page commit**, triggered only by the packet whose address is exactly `0x0801FFF0`
(`0x080031B8-0x0800326A`):

1. `staging[0x000..0x01F] = flash[0x0801F800..0x0801F81F]` — the per-unit 32-byte header always comes from
   the *current* flash, never from the image.
2. `if (staging[0x7F5] == flash[0x0801FFF5])` (the new **layout byte** equals the currently stored one):
   `staging[0x020..0x7EF] = flash[0x0801F820..0x0801FFEF]` — this preserves the user's programs/settings
   across updates of the same layout. (If the layout byte differs, the host-sent bytes stay.)
3. unlock; `FLASH_STS = 0x34`; erase **two** sectors: `0x0801F800` and `0x0801FC00` (loop step 0x400);
   lock.
4. unlock; `FLASH_STS = 0x34`; program **512 words** (`0x800` bytes) from `staging[0..0x7FF]` to
   `0x0801F800`; lock.
5. reply `F2`.

Consequences:

- Bytes `0x1FFF0-0x1FFFF` are **always** taken from the host packet at offset `0x1FFF0` (VID, PID, `0xFF`,
  layout byte, version, checksum). Bytes `0x1F800-0x1F81F` always come from current flash. Bytes
  `0x1F820-0x1FFEF` come from the host only when the layout byte changes.
- **The packet at offset `0x1FFF0` must be the last C2 of the whole transfer.** All packets for
  `0x1F800-0x1FFE0` must precede it (ascending order does), otherwise staging RAM is uninitialised.
- Re-sending the `0x1FFF0` packet is idempotent (it re-derases/re-programs the last 2 sectors and re-reads
  the preserved header/settings from flash).

### C3: finish — `0x08003292`

```
0x08003292  FLASH lock
0x08003296  reply[2] = 0xF3 ; send 32 bytes
0x080032A6  wait 500 ticks (= 10 ms)
0x080032C2  if (flash[0x08004FFF] == flash[0x08009FFF]) {
                display "Upgrade - Completed" + "v<1FFF6:02X>.<1FFF7:02X>"
                wait 50000 ticks (= 1 s)
            }
0x08003348  *(uint8_t*)0x20001740 = 1
0x0800334E  return
```

The main loop (`0x08004038-0x0800404E`) polls `0x20001740`; when it is 1 it does `cpsid i` and
`NVIC_SystemReset` (`0x08003F0C`: `SCIR->AIRCR = 0x05FA0004`, preserving the priority-group bits).
C3 itself does **not** commit anything; the last page was already committed by the C2 `0x1FFF0` packet.
It always replies `F3`; there is no `E3`.

After `F3` the device waits 10 ms; if the staged bootloader matches the live one it displays "Completed" for
1 s, then resets. Expect USB disconnect within ~1.1 s of the `F3` reply.

### Verify / readback

**None.** There is no read-memory command. The only integrity signals are (a) the per-packet 16-bit
checksum, (b) the C4 version after flashing. The device never reads the tail checksum at `0x1FFFE`.

---

## 5. Flash controller and geometry

The bootloader talks to the AT32F415 flash controller (same register layout as STM32F1):

| Register | Address | Use |
|---|---|---|
| `FLASH_KEYR` | `0x40022004` | unlock: write `0x45670123`, then `0xCDEF89AB` (`0x0800348C`) |
| `FLASH_STS` | `0x4002200C` | status / write-1-to-clear; bootloader writes `0x34` after every operation (`0x080035F6`) |
| `FLASH_CTRL` | `0x40022010` | bit1 = sector erase (`|=2`), bit6 = start (`|=0x40`), bit0 = program (`|=1`), bit7 = lock (`|=0x80`) |
| `FLASH_ADDR` | `0x40022014` | sector address for erase (`0x080034E0`), word address for program |
| `FLASH_SIZE` | `0x1FFFF7E0` | flash size in KiB (`0x80` = 128 KiB); used by the driver's bounds check (`0x08003500`) |

Driver functions: unlock `0x0800348C`, lock `0x0800349E`, `erase_sector(addr)` `0x080034AC`
(writes `addr` to `FLASH_ADDR`, `CTRL|=2`, `CTRL|=0x40`, polls), `program_word(addr, word)` `0x0800355A`
(`CTRL|=1`, `*(uint32_t*)addr = word`, polls), status/ready `0x080035FE`/`0x08003628`, clear flags `0x080035F6`.

**Sector size:** the erase loop steps **0x400 (1 KiB)** and the last-page commit erases the 2 KiB region
`0x0801F800-0x0801FFFF` with **two** 1 KiB sector erases (`0x1F800` and `0x1FC00`). This matches the
AT32F415 128 KiB configuration, whose main memory is 128 sectors of 1 KiB (Artery documents 2 KiB sectors only
for the 256 KiB parts; see [Artery FAQ0048](https://www.arterychip.com/download/FAQ/FAQ0048_Flash_page_erase_issue_EN_V2.0.0.pdf)
and the [AT32F415 reference manual](https://www.arterytek.com/download/RM/RM_AT32F415_V2.05_EN.pdf)). The
1 KiB step is therefore not an over-erase: **C1 erases exactly sectors 20-125**.

---

## 6. Mode discrimination (bootloader vs application)

### Bootloader `main` — `0x08003F28`

```
0x08003F36  board init
0x08003F3A.. wait 0x2710 ticks (= 10000 x 20 us = 200 ms)
0x08003F5A  r7 = 0x0801FFF6
0x08003F5C  if (flash[0x0801FFF6] == 0xFF) -> UPDATE MODE        ; 0x08003FD0
0x08003F62  if (flash[0x0801FFF7] == 0xFF) -> UPDATE MODE
0x08003F6C  r8 = GPIOC (0x40011000); GPIOC_OCTL = 0xFF
0x08003F78  GPIOB (0x40010C00): PB8 low (CLR 0x100), PB9 high (SCR 0x200)
0x08003F90.. wait 250 ticks (= 5 ms)
0x08003FAA  if (read PC8  == 1) -> BOOT APP
0x08003FBA  if (read PC11 == 1) -> BOOT APP
            else                -> UPDATE MODE
0x08003FC6  cpsid i
0x08003FC8  r6 = *(uint32_t*)0x0800A004          ; application reset vector = 0x08018A69
0x08003FCE  bx r6                                ; jump; MSP is NOT reloaded
```

So **update mode** is entered when either version byte is `0xFF`, **or** both PC8 and PC11 are low at power-up
(holding BANK + PROG SELECT as instructed by the updater). This key check runs **before** the jump to the
application, so it is always possible to force update mode even when the app is half-written.

Update mode (`0x08003FD0`): show "Upgrade" + `vXX.XX`, start USB, then loop:
`0x20001740 = 0`; `while (1) { poll_hid_out(0x08002F74); if (0x20001740) reset; }`.

### How the host detects the mode

Send `55 4F C4 …`:

- Bootloader: `55 49 F4 vH vL 00 …` — version bytes from `0x0801FFF6/7`.
- Application: `55 49 E4 00 00 00 …` — the app's HID handler (`0x08018350`) only implements `C4` and always
  answers `E4` with no version. All other commands are ignored (no reply).

The updater's Connect therefore probes with C4 and treats `E4` as "device is running the application, cannot
flash". There is **no** descriptor-level difference between the modes.

### Application-side HID handler — `0x08018350`

The app's EP1 OUT callback (`0x08012A80` area) copies the 32-byte report to `0x200039A0` and sets flag
`0x20003B6E`. `0x08018350` polls the flag, checks `55 4F`, and only for `C4` builds `55 49 E4` in
`0x200039C0` and sends it. There is no C1/C2/C3 support in the application.

### Entering the bootloader from the running application

Same as the STM variant: **there is no software path**. The app never writes `0x0801FFF6/7` and never resets
into update mode. The only ways are the power-up button combo or version bytes already erased.

The version bytes are only modified by the C2 packet at `0x1FFF0` (via the last-page commit), i.e. by the
updater itself.

---

## 7. Safety / recoverability (critical)

### 7.1 The live bootloader is never touched by the protocol

- C1's erase loop starts at **0x08005000** (`0x08003038`, literal @file 0x33AC = `0x08005000`); sectors 0-19
  (`0x08000000-0x08004FFF`) are not erased.
- C2 rejects every address `addr < 0x08005000` (`0x080030A0-0x080030B6`) and returns `F2` **without writing**.
- There is no other flash-write code path: `program_word` (`0x0800355A`) is called only from the C2 direct-write
  path (`0x08003166`) and the last-page commit (`0x08003256`); `erase_sector` (`0x080034AC`) only from the C1
  loop (`0x08003046`) and the commit (`0x0800321E`); every flash-register access is inside the driver
  `0x0800348C-0x08003628`.

Therefore a firmware update driven by the bootloader can never destroy the bootloader. Any interruption of C1,
C2 or C3 leaves the bootloader intact and reachable by holding BANK + PROG SELECT at the next power-up.

### 7.2 The staged copy is erased and host-writable — and the application may apply it

`0x08005000-0x08009FFF` **is** erased by C1 and written by C2. The application applies it at every boot
(`0x080180D4-0x0801810E`, copy routine `0x080182BC`):

```
0x080180E6  NVIC_SetVectorTable(0x08000000, 0x0000A000)   ; VTOR = 0x0800A000
0x080180F2  r0 = 0x08009FFF ; r1 = 0x08004FFF
0x080180F6  a = flash[0x08004FFF]
0x080180F8  b = flash[0x08009FFF]
0x080180FE  if (a == b)                -> skip
0x08018102  if (b == 0xFF)             -> skip
0x08018106  cpsid i
0x08018108  copy_staged_bootloader()    ; 0x080182BC
0x0801810C  skipped = 1
```

`0x080182BC`:

```
0x080182BE  FLASH unlock
0x080182CC  for (addr = 0x08000000; addr < 0x08005000; addr += 0x400)   ; 20 x 1 KiB sectors
0x080182D2      erase_sector(addr)
0x080182DE      FLASH_STS = 0x34
0x080182E4  for (src = 0x08005000; src < 0x0800A000; src += 4)          ; 0x5000 bytes
0x080182F6      program_word(dst, *(uint32_t*)src); dst += 4
0x08018306  FLASH lock
```

There is **no error handling and no watchdog**: on a flash error it keeps going; a power loss during this
~20-sector-erase + 20 KiB copy window leaves the live bootloader half-erased/copied → the unit cannot boot at
all (SWD/recovery-programmer required). This is the only brick risk in the whole design and it is the AT32
analogue of the STM `0x4000-0x7FFF` issue.

**When does the copy run?** Only when `flash[0x08004FFF] != flash[0x08009FFF]` **and** `flash[0x08009FFF] != 0xFF`.
In the stock `AT.bin`, `[0x0000:0x5000) == [0x5000:0xA000)`, so both marker bytes are equal (`0x04`) and the copy
never runs for a stock-to-stock update. Because C2 writes ascending and C1 already erased the staged region:

- interruption anywhere before the C2 packet at `0x9FF0` leaves `flash[0x9FFF] == 0xFF` → copy skipped;
- once the `0x9FF0` packet has been written, the entire staged copy `0x5000-0x9FFF` is complete.

### 7.3 Interruption table

| Interrupted during | Live bootloader | `flash[0x1FFF6/7]` (version) | `flash[0x9FFF]` | Next power-up |
|---|---|---|---|---|
| C1 erase | untouched | untouched (old version) | 0xFF | Bootloader jumps to half-erased app (faults/hangs); app-side copy is suppressed (0x9FFF=0xFF). **Hold BANK+PROG SELECT to get update mode.** |
| C2 packets `< 0x9FF0` | untouched | untouched | 0xFF | same as above |
| C2 packet `0x9FF0` (writes the staged marker) | untouched | untouched | image byte (`0x04`) | staged copy complete: if it equals the live bootloader, no copy; if it is a *different* bootloader, the app copies it at boot (brick risk on power loss during the copy) |
| C2 packets `0xA000..0x1FFE0` | untouched | untouched | image byte | bootloader jumps to half-written app; buttons recover |
| C2 packet `0x1FFF0` (last-page erase + 512-word program, tens of ms) | untouched | may become 0xFF | image byte | if version = 0xFF the device **stays in update mode automatically**; otherwise normal boot |
| after `0x1FFF0`, before C3 | untouched | new | image byte | boots the new image normally |
| C3 / reset | untouched | new | image byte | normal |

### 7.4 Recoverability conclusion

- Flashing the **official `AT.bin`** (or any image with `[0x0000:0x5000) == [0x5000:0xA000)` = the stock
  bootloader, correctly composed tail) is **safe and always recoverable by re-flashing**: the live bootloader
  is never written, and an interrupted transfer is recovered with the BANK+PROG SELECT power-up.
- The only way to brick the unit is to make the application's self-copy run on a bad staged copy, or to lose
  power during that copy. That requires flashing an image whose `0x05000-0x09FFF` bytes differ from the live
  bootloader at byte `0x09FFF` (i.e. a custom bootloader or garbage in the staged region). **A third-party
  flasher must therefore keep `[0x0000:0x5000) == [0x5000:0xA000)` and send a complete 128 KiB image**,
  exactly like Akai's updater.
- There is no readback; the only post-flash check is C4's version bytes.

---

## 8. Official updater sequence (`UpdaterDlg::Update`, 0x10000EA10)

```
open HID (VID 0x09E8 / PID 0x1049 from AT.xml; usage page/usage 0, interface 0)
C4 -> expect F4 (+2 version bytes); E4 means "application mode"       [3000 ms, 3 retries]
C1 -> expect F1                                                       [3000 ms, 3 retries]
for section (binStart 0, size 0x20000, mcuStart 0):
    for off in 0 .. 0x1FFF0 step 16:  (all 8192 packets, ascending)
        C2(off) -> expect F2 (E2 = error)                             [3000 ms, 3 retries]
C4 -> expect F4, log version
C3 -> expect F3
```

`blockCount = 64` in `AT.xml` is only the progress-bar total (64 × 2 KiB); the transfer is 8192 × 16 B.

Timing units in the AT32 bootloader: SysTick is configured as `SystemCoreClock / 50000`
(`0x080010C4` → `SysTick_Config` `0x08001094`), i.e. **one tick = 20 µs**; the 64-bit tick counter is at
`0x20001728` (getter `0x08001104`, elapsed `0x0800110C`). Hence 10000 ticks = 200 ms, 250 = 5 ms, 500 = 10 ms,
50000 = 1 s — the same real-time constants as the STM build (which used 0.1 ms ticks).

---

## 9. AT32 vs STM32 differences

The command set, packet layout, statuses, version-byte/tail addresses and mode-detection scheme are identical.
Everything that differs is hardware geometry, and the AT32 build additionally drops the STM error-reply quirks:

| Item | STM32F070 (`STM.bin`, PID 0x0049) | AT32F415 (`AT.bin`, PID 0x1049) |
|---|---|---|
| Bootloader region | `0x0000-0x3FFF` (16 KiB) | `0x0000-0x4FFF` (20 KiB) |
| Staged copy | `0x4000-0x7FFF` (16 KiB) | `0x5000-0x9FFF` (20 KiB) |
| Application start | `0x8000` | `0xA000` (SP `0x20004B70`, reset `0x08018A69`) |
| Sector/page size | 2 KiB (0x800) | **1 KiB (0x400)** |
| C1 erase start | `0x08004000` | **`0x08005000`** |
| C1 erase step / count | `+0x800`, 55 sectors of 2 KiB (verified in STM.bin: `0x080019AE` step 0x800, range 0x4000..<0x1F800) | **`+0x400`, 106 sectors of 1 KiB** |
| C1 end | `0x0801F7FF` | `0x0801F7FF` (same) |
| C2 protection boundary | `addr < 0x08004000` → F2, no write | **`addr < 0x08005000`** → F2, no write |
| Last-page commit erase | 1 × 2 KiB sector `0x1F800` | **2 × 1 KiB sectors `0x1F800`, `0x1FC00`** |
| Last-page program | 512 words (0x800 B) | 512 words (0x800 B) — same |
| Staging RAM base | `0x200000A8` | **`0x20000C30`** |
| C1 erase failure reply | `E2` then `F1` | **none — always `F1`** |
| C2 program failure reply | `E2` then `F2` | **none — always `F2`** |
| `E1`/`E3` | never sent | never sent |
| C3 "Completed" marker test | `flash[0x3FFF] == flash[0x7FFF]` | `flash[0x4FFF] == flash[0x9FFF]` |
| App self-copy condition | `flash[0x3FFF] != flash[0x7FFF] && flash[0x7FFF] != 0xFF` | `flash[0x4FFF] != flash[0x9FFF] && flash[0x9FFF] != 0xFF` |
| Version bytes | `0x0801FFF6/7` | `0x0801FFF6/7` (same) |
| Tail | VID/PID, layout `0xFF 09`, version, BE checksum | same layout; `09 E8 10 49 FF 09 01 26 … E2 FF` |
| Transport / payload / checksum / counter / stop-and-wait | 32-byte HID, BE offset, BE 16-bit sum | **identical** |

Note that the AT32 bootloader **silently accepts** a C2 write that fails to program (no `E2`), so a flasher
should not treat `F2` as proof the data landed; it should verify the C4 version at the end and consider
re-running C1+C2 on any suspicion.

---

## 10. Draft Python flasher (hidapi)

```python
#!/usr/bin/env python3
"""mpk3flash_at.py - MPK mini mk3 AT32 (PID 0x1049) HID bootloader flasher.
Follows the AT32 bootloader exactly; the safety gates are mandatory."""
import hashlib, struct, sys
import hid  # pip install hidapi

VID, PID = 0x09E8, 0x1049
IMG_SIZE = 0x20000
PKT = 16
BOOT_BL_LO, BOOT_BL_HI = 0x0000, 0x5000
STAGED_LO, STAGED_HI = 0x5000, 0xA000
APP_LO, APP_HI = 0xA000, 0x20000
# stock v1.26 bootloader block (20 KiB), identical in both copies
STOCK_BL_SHA256 = "5ff9b25d5ba43de4218503346668937289f06abb7c9a97dc82d66cecdb8d01d6"

def sum16(b): return sum(b) & 0xFFFF

def validate_image(img: bytes) -> bytes:
    assert len(img) == IMG_SIZE, "image must be exactly 128 KiB"
    bl = img[BOOT_BL_LO:BOOT_BL_HI]
    assert hashlib.sha256(bl).hexdigest() == STOCK_BL_SHA256, "0x0000-0x4FFF != stock bootloader"
    assert img[STAGED_LO:STAGED_HI] == bl, \
        "0x5000-0x9FFF MUST be an exact copy of the bootloader (the app copies it over 0x0!)"
    assert img[0x1FFF0:0x1FFF4] == bytes([0x09, 0xE8, 0x10, 0x49]), "VID/PID tail"
    assert img[0x1FFF5] != 0xFF, "layout byte"
    assert img[0x1FFF6] != 0xFF and img[0x1FFF7] != 0xFF, "version bytes must not be 0xFF"
    msp, rst = struct.unpack_from("<II", img, APP_LO)
    assert 0x20000000 < msp <= 0x20008000 and 0x0800A000 <= (rst & ~1) < 0x08020000 and rst & 1
    ck = sum16(img[:0x1FFFE])
    if struct.unpack_from(">H", img, 0x1FFFE)[0] != ck:
        img = img[:0x1FFFE] + struct.pack(">H", ck)  # housekeeping; device ignores it
    return img

class Dev:
    def __init__(self):
        cands = [d for d in hid.enumerate(VID, PID)
                 if d.get("usage_page") in (0xFFA0, None, 0) and d.get("interface_number") in (0, -1)]
        if not cands: raise SystemExit("MPK mini 3 (AT, PID 0x1049) HID interface not found")
        self.h = hid.device(); self.h.open_path(cands[0]["path"])
    def drain(self):
        while self.h.read(64, timeout_ms=10): pass
    def xfer(self, pkt: bytes, timeout_ms: int) -> bytes:
        assert len(pkt) == 32
        self.drain()
        if self.h.write(b"\x00" + pkt) < 0: raise IOError("HID write failed")
        r = bytes(self.h.read(32, timeout_ms=timeout_ms))
        if len(r) < 4: raise TimeoutError("no reply")
        if r[0:2] != b"UI": raise IOError(f"bad reply {r.hex()}")
        return r

def cmd(c): return bytes([0x55, 0x4F, c]) + bytes(29)

def c2(off, data, seq):
    p = bytearray(32)
    p[0:3] = b"\x55\x4F\xC2"
    p[3:7] = struct.pack(">I", off)            # big-endian offset; device ORs 0x08000000
    p[7:9] = struct.pack(">H", seq & 0xFFFF)   # ignored by the device; mimic the updater
    p[9:25] = data
    p[30:32] = struct.pack(">H", sum16(data))  # big-endian additive checksum
    return bytes(p)

def flash(img: bytes, dry_run=True):
    img = validate_image(img)
    d = Dev()
    r = d.xfer(cmd(0xC4), 3000)
    if r[2] == 0xE4: raise SystemExit("Device is in APPLICATION mode. Unplug, hold BANK+PROG SELECT, replug.")
    if r[2] != 0xF4: raise SystemExit(f"unexpected C4 reply {r.hex()}")
    print(f"bootloader OK, current fw v{r[3]:02X}.{r[4]:02X}")
    if dry_run: return
    r = d.xfer(cmd(0xC1), 15000)               # erase 106 x 1 KiB sectors 0x5000-0x1F7FF, ~2-5 s
    if r[2] != 0xF1: raise SystemExit(f"erase failed {r.hex()}")
    # ascending order is REQUIRED: the packet at 0x1FFF0 commits the staged last page
    for i, off in enumerate(range(0, IMG_SIZE, PKT)):
        if off < STAGED_LO: continue            # 0x0000-0x4FFF is protected (F2, no write)
        r = d.xfer(c2(off, img[off:off+PKT], i), 3000)
        if r[2] != 0xF2:
            raise SystemExit(f"write failed at 0x{off:05X}: {r.hex()} -> re-run from C1 "
                             f"(device stays recoverable)")
    r = d.xfer(cmd(0xC4), 3000)
    assert r[2] == 0xF4 and (r[3], r[4]) == (img[0x1FFF6], img[0x1FFF7]), "version mismatch after write"
    r = d.xfer(cmd(0xC3), 3000)                 # device resets after ~10 ms .. 1.1 s
    assert r[2] == 0xF3
    print("done; device rebooting")

if __name__ == "__main__":
    flash(open(sys.argv[1], "rb").read(), dry_run="--dry" in sys.argv)
```

Notes and uncertainties:

- **Skipping/among packets:** below `0x08005000` the device returns `F2` without writing, so packets may be
  skipped there, but sending them is harmless and matches Akai's updater. Never skip or reorder packets at or
  above `0x0801F800`: staging RAM is uninitialised and the `0x1FFF0` packet must be last.
- **Retries:** the AT32 bootloader does not report program errors, so a lost reply can be retried for staging
  packets (`>= 0x1F800`, RAM only). For flash packets a re-send of an already-programmed address may program
  `0xFFFFFFFF` over good data (the driver ignores the error); on any unexpected reply, restart from C1.
- **hidapi:** on macOS `write(b"\x00" + pkt)` maps to `SetReport(Output, ID 0)` like the official updater; on
  Linux hidraw uses the interrupt OUT endpoint. The bootloader has no SET_REPORT handler, so a control-pipe-only
  fallback will not work.
- **Stop-and-wait is mandatory** — the device ring is 4 reports with no flow control.

---

## 11. Evidence index

| Claim | Evidence (absolute address / file offset) |
|---|---|
| Bootloader = `0x0-0x4FFF`, staged copy = `0x5000-0x9FFF`, identical | `AT.bin[0:0x5000] == AT.bin[0x5000:0xA000]`; vector tables at 0x0000 and 0x5000 identical (SP 0x20002748, reset 0x0800436D); app vector at 0x0A000 (SP 0x20004B70, reset 0x08018A69) |
| 1 KiB sectors, 0x400 step | C1 loop `0x08003038-0x08003054` (`adds.w sb,sb,#0x400`); last-page erase loop `0x08003216-0x0800322C` (0x400 step, 0x1F800→0x1FFFF) |
| C1 erase range | `0x08003038` `ldr sb,=0x08005000` (lit @0x33AC); `0x0800303C` `ldr r0,=0x0801F800` (lit @0x33B0); loop cmp/bhs @0x08003040 |
| C2 protection boundary | `0x080030A0` `ldr r0,=0x08005000`; `0x080030A2` `cmp r7,r0`; `0x080030A4` `bhs` → write path; else F2 @0x080030A6 |
| C2 upper bound → status 0 | `0x080030B8` `ldr r0,=0x08020000`; `0x080030BC` `blo` else send untouched zeroed reply |
| Big-endian offset | `0x0800307E-0x0800309A`: `p[3]<<24 | p[4]<<16 | p[5]<<8 | p[6]`, then `orrs #0x08000000` |
| Counter ignored | Bytes 7/8 of the packet are never loaded; only 3,4,5,6,9..24,30,31 are read |
| Big-endian checksum, D0..D15 only | `0x080030CA-0x08003102`: 16-byte sum vs `(p[30]<<8)|p[31]`; mismatch → `E2` @0x08003280 |
| Data = 4 LE words | `0x08003104-0x0800313A` |
| Flash program path | `0x0800313C-0x0800317C` → `program_word` `0x0800355A` |
| Staging base / mapping | `0x08003182-0x080031B0`; lit @0x33BC = `0x20000C30`; constant `0xF7FE0800 == -(0x0801F800)` @0x33C0 |
| Commit only at 0x1FFF0 | `0x080031B2` `ldr r0,=0x0801FFF0` (lit @0x33C4); `0x080031B4` `cmp r7,r0`; `bne` → reply F2 |
| Header preservation | `0x080031B8-0x080031D6`: copy flash[0x1F800..0x1F81F] → staging[0..0x1F] |
| Settings preservation if layout equal | `0x080031D6-0x0800320C`: staging[0x7F5] vs flash[0x1FFF5]; copy 0x7D0 bytes from flash[0x1F820] |
| Last-page erase (2 sectors) + 512 words | `0x0800320C-0x0800326A` |
| C1 always F1 / statuses | `0x0800305A` `movs r0,#0xF1`; erase return ignored at `0x08003046` |
| C2 always F2 / E2 only on checksum | `0x0800326E` (`movs #0xF2`), `0x08003280` (`movs #0xE2`) |
| C3 F3 + 10 ms + marker + 1 s | `0x08003292-0x0800334E`; lits 0x08004FFF @0x33CC, 0x08009FFF @0x33D0, version @0x33D8/0x33DC, flag 0x20001740 @0x33E0 |
| C4 reply F4 + version | `0x08003350-0x0800336E`; lits 0x0801FFF6 @0x33D8, 0x0801FFF7 @0x33DC |
| Reset | `0x08003F0C-0x08003F24` (AIRCR `0xE000ED0C` = `0x05FA0004`); main loop `0x08004038-0x0800404E` |
| Mode check | `0x08003F5A-0x08003FCE`; lits 0x0801FFF6 @0x4068, 0x0801FFF7 @0x406C, 0x0800A004 @0x4078 |
| Reply buffer / ring | reply `0x200016F0` zeroed @0x08002FBA; ring `0x20001630`, wr `0x2000173E`, rd `0x2000173C` |
| HID OUT callback / send | `0x080037A6` (EP1, +0x20 mod 0x80), `0x080037DC` (state==3 check at `[0x2000019C+0x112]`) |
| HID report length 52 / config length 0x85 / device desc 18 | `0x08003728` (`min(wLength,0x34)` → `0x200000C8`), `0x0800378A` (0x85 → `0x20000040`), `0x08004098` (0x12 → `0x20000148`) |
| String getters (ASCII source) | `0x080040AC` (`0x0800437C` "MPK mini 3"), `0x080040C2` (`0x080043C0` "AKAI"), `0x080040EA` (`0x0800431C`), `0x08004100` (`0x08004348`) |
| SysTick = 20 µs | `0x080010C4`: `movw r1,#0xC350` (50000), `udiv r0,SystemCoreClock,r1`, then `SysTick_Config` `0x08001094` (LOAD @0xE000E014, CTRL=7 @0xE000E010); counter `0x20001728`, getters `0x08001104`/`0x0800110C` |
| Flash driver | unlock `0x0800348C`, lock `0x0800349E`, erase `0x080034AC`, program `0x0800355A`, clear flags `0x080035F6`, registers `0x40022004/0C/10/14`, size `0x1FFFF7E0` |
| App: C4→E4 only | `0x08018350` (checks `55 4F`, then `C4` → `E4`), buffers `0x200039A0` / `0x200039C0`, flag `0x20003B6E` |
| App: bootloader self-copy | condition `0x080180F2-0x0801810E`, copy `0x080182BC` (erase 0x0-0x4FFF step 0x400; copy 0x5000-0x9FFF) |
| Tail / version / checksum | `AT.bin` 0x1FFF0: `09 E8 10 49 FF 09 01 26 FF FF FF FF FF FF E2 FF`; BE sum of 0x0-0x1FFFD = 0xE2FF |

---

## 12. Limitations / open items

- **USB descriptor byte layout.** The device/config/string descriptors are assembled in RAM at boot
  (`0x20000148` device, `0x20000040` config, `0x20000052` HID, `0x200000C8` report) from initialized-data
  templates at `0x080044C4-0x080045FF` (bootloader) and `0x08018F30-0x08019070` (application). Those templates
  are not stored as a plain USB descriptor array (only the first bytes `09 02 85 00 03 01 00 80 …` and the
  VID/PID pair `E8 09 49 10` are recognisable; the rest uses a vendor/encoded packing). Consequently
  bcdDevice, bMaxPower and the exact string-descriptor indices were not extracted. This does **not** affect
  the flashing protocol: enumeration is HID interface 0 with 32-byte EP 0x81/0x01 and 32-byte reports, and the
  host matches on VID/PID, which are verified.
- The scan of the updater's AT-variant verify function (`UpdaterDlg::VerifyBinAT`, 0x10000D260) was only
  spot-checked; the flashing loop (`UpdaterDlg::Update`, 0x10000EA10) is shared with the STM variant, which is
  the basis for "the host sequence is identical".
- Nothing here was validated on hardware; all conclusions are from static analysis of `AT.bin` plus the
  updater XML/symbols.
