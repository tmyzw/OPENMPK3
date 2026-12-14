#!/usr/bin/env python3
"""Pack an OPENMPK3 app binary into a full 128 KiB image accepted by Akai's updater/bootloader.

  python3 tools/mkimage.py APP OUT [--variant stm|at] [--stock FILE] [--version 02.00]

  bootloader  copied byte-for-byte from the official stock image: 0x0000-0x3FFF (STM32F070) or
              0x0000-0x4FFF (AT32F415), plus the staged copy at 0x4000-0x7FFF / 0x5000-0x9FFF that the
              stock app restores it from
  app         at 0x8000 (stm, PID 0x0049) or 0xA000 (at, PID 0x1049)
  tail        at 0x1FFF0: VID(BE) PID(BE) FF 09 VER(2) FF.. CHECKSUM(BE16 = sum of bytes[0:0x1FFFE])
"""
import argparse, hashlib, os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mpk_variants as variants

SIZE, TAIL = variants.IMAGE_SIZE, variants.TAIL_OFF


def checksum(img):
    return sum(img[:SIZE - 2]) & 0xFFFF


def build(stock, app, version, variant='stm'):
    v = variants.get(variant)
    if len(stock) != SIZE:
        sys.exit('stock image must be 128 KiB')
    if variants.detect_variant(stock) is not v:
        sys.exit(f'stock image is not the {v.key} variant ({v.name}, PID 0x{v.pid:04X})')
    if checksum(stock) != struct.unpack('>H', stock[-2:])[0]:
        sys.exit('stock image checksum mismatch')
    if hashlib.sha256(stock[:v.bootloader_size]).hexdigest() != v.bootloader_sha256:
        sys.exit(f'stock image does not contain the known-good {v.key} bootloader')
    bl = stock[:v.bootloader_size]
    staged = stock[v.staged_off:v.app_base]
    if staged != bl:
        sys.exit('stock image staged copy does not equal its bootloader')
    if len(app) > v.app_limit:
        sys.exit(f'app too big for the {v.key} variant: {len(app)} > {v.app_limit}')
    want = variants.detect_app(app)
    if want is not None and want is not v:
        sys.exit(f'app looks like a {want.key} variant app, not {v.key}')
    sp, rv = struct.unpack('<II', app[:8])
    if not (variants.RAM_START < sp <= variants.RAM_END):
        sys.exit(f'app vector table looks wrong: sp={sp:#x}')
    if not (rv & 1 and v.app_flash_base <= (rv & ~1) < v.app_flash_end):
        sys.exit(f'app vector table looks wrong: reset={rv:#x} (expected {v.app_flash_base:#x}-{v.app_flash_end:#x})')
    img = bytearray(b'\xff' * SIZE)
    img[:v.bootloader_size] = bl                               # Akai bootloader, untouched
    img[v.staged_off:v.app_base] = staged                      # staged copy the stock app restores from
    img[v.app_base:v.app_base + len(app)] = app
    img[TAIL:TAIL + 16] = stock[TAIL:TAIL + 16]                # VID/PID/marker from stock
    img[variants.VERSION_OFF:variants.VERSION_OFF + 2] = bytes(version)
    img[-2:] = struct.pack('>H', checksum(img))
    # Safety: the stock app restores 0x0000-0x3FFF/0x4FFF from the staged copy when the boundary bytes
    # differ, and the bootloader stays in update mode only if the version bytes are not 0xFF.
    assert bytes(img[:v.bootloader_size]) == bl, 'bootloader area must equal stock'
    assert bytes(img[v.staged_off:v.app_base]) == bl, 'staged copy must equal the bootloader'
    assert hashlib.sha256(img[:v.bootloader_size]).hexdigest() == v.bootloader_sha256, 'unexpected bootloader hash'
    assert bytes(img[TAIL:TAIL + 4]) == v.tail_vid_pid, 'tail VID/PID must match the variant'
    assert 0xFF not in img[variants.VERSION_OFF:variants.VERSION_OFF + 2], 'version bytes must not be 0xFF'
    return bytes(img)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('app'); ap.add_argument('out')
    ap.add_argument('--variant', choices=sorted(variants.VARIANTS), default='stm',
                    help='hardware variant of the app (default: stm, PID 0x0049)')
    ap.add_argument('--stock',
                    help="Akai's official 128 KiB image for the variant (default: stock/<variant file>; "
                         "get it with: python3 tools/get_stock_firmware.py)")
    ap.add_argument('--version', default='02.00', help='major.minor shown by the updater, e.g. 02.00')
    a = ap.parse_args()
    v = variants.get(a.variant)
    stock_path = a.stock or v.stock_path
    if not os.path.exists(stock_path):
        sys.exit(f'missing {stock_path}\nRun first:  python3 tools/get_stock_firmware.py   '
                 f'(downloads Akai\'s official firmware for both variants)')
    maj, mnr = (int(x, 16) for x in a.version.split('.'))
    app = open(a.app, 'rb').read()
    img = build(open(stock_path, 'rb').read(), app, (maj, mnr), v.key)
    open(a.out, 'wb').write(img)
    print(f'{a.out}: {v.key} ({v.name}, PID 0x{v.pid:04X}) app {len(app)} bytes, '
          f'version {maj:02x}.{mnr:02x}, checksum {checksum(img):#06x}, sha256 {hashlib.sha256(img).hexdigest()}')
