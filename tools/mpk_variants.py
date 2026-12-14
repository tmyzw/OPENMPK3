#!/usr/bin/env python3
"""Per-hardware-variant constants for the Akai MPK mini mk3, shared by the tools.

Two units exist. Both have USB VID 0x09E8 and run the same HID bootloader protocol, but the MCU, USB
PID, bootloader size, staged-bootloader copy and application base differ:

  key  MCU            USB PID   bootloader (protected)  staged copy     app base  Akai stock image
  stm  STM32F070RB    0x0049    0x0000-0x3FFF           0x4000-0x7FFF   0x8000    STM.bin (v1.26)
  at   AT32F415RBT7   0x1049    0x0000-0x4FFF           0x5000-0x9FFF   0xA000    AT.bin  (v1.26)

The values come from Akai's official macOS updater v1.26 (`STM.bin` / `AT.bin`, 0x20000 bytes each).
Every image ends with a 16-byte tail at 0x1FFF0: VID(BE) PID(BE), 0xFF, 0x09 (settings layout),
version 2 bytes, padding, then a big-endian 16-bit byte sum of bytes[0:0x1FFFE] at 0x1FFFE.

An app-only OPENMPK3 release file (APP.bin, vector table at offset 0) has no variant marker; the tools
decide its variant from the connected device or from the reset-handler address when that is unambiguous.
"""
import os, struct

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STOCK_DIR = os.path.join(ROOT, 'stock')

VID = 0x09E8
FLASH_BASE = 0x08000000
IMAGE_SIZE = 0x20000          # 128 KiB, the updater's fixed image size
TAIL_OFF = 0x1FFF0            # VID/PID/layout/version tail
VERSION_OFF = 0x1FFF6         # two version bytes (0xFF means "stay in update mode")
CHECKSUM_OFF = 0x1FFFE        # big-endian 16-bit byte sum of bytes[0:CHECKSUM_OFF]
RAM_START, RAM_END = 0x20000000, 0x20008000   # stack pointer range accepted in an app vector table


class Variant:
    """One MPK mini mk3 hardware variant."""

    def __init__(self, key, name, pid, bootloader_size, staged_off, app_base, app_end,
                 stock_name, resource_name, bootloader_sha256, stock_sha256):
        self.key = key
        self.name = name
        self.pid = pid
        self.bootloader_size = bootloader_size      # 0x4000 / 0x5000, protected: the bootloader never writes it
        self.staged_off = staged_off                # 0x4000 / 0x5000, == bootloader_size
        self.app_base = app_base                    # 0x8000 / 0xA000
        self.app_end = app_end                      # first address after OPENMPK3's app region
        self.stock_name = stock_name
        self.resource_name = resource_name          # file name inside the updater app/zip
        self.bootloader_sha256 = bootloader_sha256  # SHA-256 of stock[0:bootloader_size]
        self.stock_sha256 = stock_sha256            # SHA-256 of the whole stock image

    @property
    def stock_path(self):
        return os.path.join(STOCK_DIR, self.stock_name)

    @property
    def app_limit(self):
        return self.app_end - self.app_base

    @property
    def app_flash_base(self):
        return FLASH_BASE + self.app_base

    @property
    def app_flash_end(self):
        return FLASH_BASE + self.app_end

    @property
    def tail_vid_pid(self):
        """The 4 tail bytes at 0x1FFF0: VID big-endian, then PID big-endian."""
        return bytes([VID >> 8, VID & 0xFF, self.pid >> 8, self.pid & 0xFF])

    def __repr__(self):
        return f'Variant({self.key!r})'


VARIANTS = {v.key: v for v in (
    Variant('stm', 'STM32F070RB', 0x0049, 0x4000, 0x4000, 0x8000, 0x15000,
            'MPKmini3_v1.26_STM32F070_pid0049.bin', 'STM.bin',
            'f5503cee0bc42c1412fddca36198f8b9736d09a60ee5a41ace3ee1a270cb8c38',
            '2c006142134bcc66116f25f04c091f4c62e2b97984beecfdbffc8a93db602a19'),
    Variant('at', 'AT32F415RBT7', 0x1049, 0x5000, 0x5000, 0xA000, 0x17000,
            'MPKmini3_v1.26_AT32F415_pid1049.bin', 'AT.bin',
            '5ff9b25d5ba43de4218503346668937289f06abb7c9a97dc82d66cecdb8d01d6',
            'b2a8c30125d8d93fae59b8726140c8887ca806c16808f8cbdb753813e91b7392'),
)}


def get(key):
    v = VARIANTS.get(key)
    if v is None:
        raise SystemExit(f'unknown variant {key!r} (expected one of: {", ".join(VARIANTS)})')
    return v


def from_pid(pid):
    """Variant for a USB product id, or None."""
    for v in VARIANTS.values():
        if v.pid == pid:
            return v
    return None


def detect_variant(image):
    """Variant of a full 128 KiB image, from the tail VID/PID at 0x1FFF0; None if it has no known tail."""
    if len(image) < TAIL_OFF + 4:
        return None
    tail = image[TAIL_OFF:TAIL_OFF + 4]
    if tail[:2] != bytes([VID >> 8, VID & 0xFF]):
        return None
    return from_pid((tail[2] << 8) | tail[3])


def detect_app(app):
    """Variant of an app-only binary, from its reset handler when that is unambiguous; None otherwise.

    The two app regions overlap (0xA000-0x14FFF is valid for both), so an app based at 0xA000 cannot be
    told apart by its vector table alone. Callers then use the connected device's variant instead."""
    if len(app) < 8:
        return None
    rv = struct.unpack_from('<I', app, 4)[0]
    hits = [v for v in VARIANTS.values() if rv & 1 and v.app_flash_base <= (rv & ~1) < v.app_flash_end]
    return hits[0] if len(hits) == 1 else None
