#!/usr/bin/env python3
"""OPENMPK3 flasher for the Akai MPK mini mk3 via Akai's HID bootloader. Works with both variants:
STM32F070RB (USB 09E8:0049) and AT32F415RBT7 (USB 09E8:1049) - the device is detected automatically.

  python3 tools/mpk_flash.py probe              # ask the device which mode it is in (safe)
  python3 tools/mpk_flash.py flash IMAGE.bin    # dry run: validate image + check bootloader
  python3 tools/mpk_flash.py flash IMAGE.bin --write

Enter update mode: unplug, hold BANK + PROG SELECT, plug USB in (screen shows "Upgrade").
Both variants speak the same bootloader protocol; only the image layout and validation differ
(tools/mpk_variants.py; docs/update-protocol.md, docs/at32-variant.md). The bootloader never writes
0x0000-0x3FFF (stm) / 0x0000-0x4FFF (at); images are
refused unless that area and the staged copy after it equal the variant's stock bootloader (the stock app
copies the staged copy over the bootloader). An app-only release file (no Akai code) is combined with
Akai's bootloader from stock/ for the detected variant, exactly as the build does.
"""
import argparse, hashlib, os, struct, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hid
import mpk_variants as V

VID = V.VID
IMAGE_SIZE, PKT = V.IMAGE_SIZE, 16
LAST_PAGE, TAIL_PKT = 0x1F800, V.TAIL_OFF
PIDS = [v.pid for v in V.VARIANTS.values()]


def sum16(b):
    return sum(b) & 0xFFFF


def validate(img: bytes, v) -> bytes:
    if len(img) != IMAGE_SIZE:
        sys.exit("image must be exactly 128 KiB")
    bl = img[:v.bootloader_size]
    if hashlib.sha256(bl).hexdigest() != v.bootloader_sha256:
        sys.exit(f"REFUSED: 0x0000-{v.bootloader_size - 1:#06X} is not the stock {v.key} bootloader")
    if img[v.staged_off:v.app_base] != bl:
        sys.exit(f"REFUSED: {v.staged_off:#06X}-{v.app_base - 1:#06X} must equal the stock bootloader (brick risk)")
    if img[V.TAIL_OFF:V.TAIL_OFF + 4] != v.tail_vid_pid:
        sys.exit(f"REFUSED: VID/PID tail is not 09E8:{v.pid:04X} ({v.key} variant)")
    if 0xFF in img[V.VERSION_OFF:V.VERSION_OFF + 2]:
        sys.exit("REFUSED: version bytes must not be 0xFF")
    sp, rv = struct.unpack_from("<II", img, v.app_base)
    if not (V.RAM_START < sp <= V.RAM_END):
        sys.exit(f"REFUSED: app vector table invalid at {v.app_base:#06x} (sp={sp:#x})")
    # The reset handler must be in this variant's application flash. The upper bound is the whole image so
    # Akai's own (larger) stock application can still be flashed for recovery; mkimage enforces OPENMPK3's
    # tighter per-variant app limit for builds.
    if not (rv & 1 and v.app_flash_base <= (rv & ~1) < V.FLASH_BASE + IMAGE_SIZE):
        sys.exit(f"REFUSED: app vector table invalid at {v.app_base:#06x} (reset={rv:#x}, "
                 f"expected {v.app_flash_base:#x}-{V.FLASH_BASE + IMAGE_SIZE:#x})")
    if struct.unpack_from(">H", img, V.CHECKSUM_OFF)[0] != sum16(img[:V.CHECKSUM_OFF]):
        sys.exit("REFUSED: image checksum mismatch")
    return img


class Dev:
    def __init__(self):
        c = [d for d in hid.enumerate(VID) if d.get("product_id") in PIDS
             and (d.get("usage_page") == 0xFFA0 or d.get("interface_number") == 0)]
        if not c:
            sys.exit("MPK mini 3 HID interface not found (is it plugged in?)")
        c.sort(key=lambda d: 0 if d.get("usage_page") == 0xFFA0 else 1)   # prefer the vendor HID interface
        self.iface = c[0]
        self.pid = self.iface["product_id"]
        self.variant = V.from_pid(self.pid)
        self.h = hid.device(); self.h.open_path(self.iface["path"])

    def drain(self):
        while self.h.read(64, timeout_ms=5): pass

    def xfer(self, pkt: bytes, timeout_ms=3000) -> bytes:
        assert len(pkt) == 32
        self.drain()
        if self.h.write(b"\x00" + pkt) < 0: raise IOError("HID write failed")
        r = bytes(self.h.read(32, timeout_ms=timeout_ms))
        if len(r) < 3: raise TimeoutError("no reply from device")
        if r[:2] != b"UI": raise IOError(f"unexpected reply {r.hex()}")
        return r


def cmd(c):
    return bytes([0x55, 0x4F, c]) + bytes(29)


def c2(off, data, seq):
    p = bytearray(32); p[0:3] = b"\x55\x4F\xC2"
    p[3:7] = struct.pack(">I", off); p[7:9] = struct.pack(">H", seq & 0xFFFF)
    p[9:25] = data; p[30:32] = struct.pack(">H", sum16(data))
    return bytes(p)


def probe(d):
    r = d.xfer(cmd(0xC4))
    if r[2] == 0xE4: return "app", None
    if r[2] == 0xF4: return "bootloader", f"{r[3]:02X}.{r[4]:02X}"
    return "unknown", r.hex()


def described(v):
    return f"{v.key} ({v.name}, USB PID 0x{v.pid:04X})"


def print_image(path, img, v):
    print(f"image OK: {path}  variant {described(v)}  version {img[V.VERSION_OFF]:02X}.{img[V.VERSION_OFF + 1]:02X}"
          f"  sha256 {hashlib.sha256(img).hexdigest()[:16]}")


def build_app(data, v):
    """Combine an app-only release file (no Akai code) with Akai's bootloader for variant v."""
    want = V.detect_app(data)
    if want is not None and want is not v:
        sys.exit(f"REFUSED: app-only file is a {want.key} variant app, but the connected device is the "
                 f"{v.key} variant (PID 0x{v.pid:04X})")
    sp, rv = struct.unpack_from("<II", data, 0) if len(data) >= 8 else (0, 0)
    if not (V.RAM_START < sp <= V.RAM_END and rv & 1 and v.app_flash_base <= (rv & ~1) < v.app_flash_end):
        sys.exit(f"not a 128 KiB image and not an OPENMPK3 app binary for the {v.key} variant "
                 f"(sp={sp:#x} reset={rv:#x})")
    if not os.path.exists(v.stock_path):
        sys.exit(f"this is an OPENMPK3 app release file: it needs Akai's {v.key} bootloader, which is not "
                 f"distributed with it.\nRun once:  python3 tools/get_stock_firmware.py   "
                 f"(downloads it from Akai's server)")
    import mkimage
    print(f"app-only release file: adding Akai's {v.key} bootloader from {os.path.relpath(v.stock_path)}")
    return mkimage.build(open(v.stock_path, "rb").read(), data, (0x02, 0x00), v.key)


def flash(path, write):
    data = open(path, "rb").read()
    if len(data) == IMAGE_SIZE:
        v = V.detect_variant(data)
        if v is None:
            sys.exit("REFUSED: 128 KiB image tail VID/PID is neither 09E8:0049 (stm) nor 09E8:1049 (at)")
        img = validate(data, v)
        print_image(path, img, v)
        d = Dev()
        if d.variant is not v:
            sys.exit(f"REFUSED: image is for the {v.key} variant but the connected device is the "
                     f"{d.variant.key} variant (PID 0x{d.pid:04X})")
    else:
        d = Dev()                                   # an app-only file is built for the detected variant
        v = d.variant
        img = validate(build_app(data, v), v)
        print_image(path, img, v)
    mode, ver = probe(d)
    if mode != "bootloader":
        sys.exit("device is running its application. Unplug, hold BANK + PROG SELECT, plug back in, retry.")
    print(f"bootloader ready ({v.key} variant, PID 0x{d.pid:04X}, installed firmware v{ver})")
    if not write:
        print("dry run only - add --write to flash"); return
    t0 = time.time()
    r = d.xfer(cmd(0xC1), 15000)
    if r[2] != 0xF1: sys.exit(f"erase failed: {r.hex()}")
    print(f"erased in {time.time() - t0:.1f}s")
    offs = [o for o in range(v.bootloader_size, IMAGE_SIZE, PKT)
            if o >= LAST_PAGE or img[o:o + PKT] != b"\xff" * PKT]    # erased flash is already 0xFF
    assert offs[-1] == TAIL_PKT
    for i, off in enumerate(offs):
        r = d.xfer(c2(off, img[off:off + PKT], off // PKT))
        if r[2] != 0xF2:
            sys.exit(f"\nwrite failed at {off:#07x}: {r.hex()}\nDevice is still recoverable: replug in update mode and re-run.")
        if i % 256 == 0 or i == len(offs) - 1:
            print(f"\r  writing {100 * (i + 1) // len(offs):3d}%  ({off:#07x})", end="", flush=True)
    print()
    mode, ver = probe(d)
    want = f"{img[V.VERSION_OFF]:02X}.{img[V.VERSION_OFF + 1]:02X}"
    if mode != "bootloader" or ver != want:
        sys.exit(f"version readback mismatch: got {mode} {ver}, want bootloader {want}")
    r = d.xfer(cmd(0xC3))
    if r[2] != 0xF3: sys.exit(f"finish failed: {r.hex()}")
    print(f"done in {time.time() - t0:.1f}s - device is rebooting into v{ver} ({v.key} variant)")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    sp.add_parser("probe")
    f = sp.add_parser("flash"); f.add_argument("image"); f.add_argument("--write", action="store_true")
    a = ap.parse_args()
    if a.cmd == "probe":
        d = Dev()
        mode, ver = probe(d)
        print(f"{mode}" + (f" v{ver}" if ver else "") + f"  variant {described(d.variant)}")
    else:
        flash(a.image, a.write)
