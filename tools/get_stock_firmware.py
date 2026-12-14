#!/usr/bin/env python3
"""Fetch Akai's official MPK mini mk3 firmware v1.26 from Akai's own server and extract the device images
for both hardware variants: STM32F070RB (PID 0x0049) and AT32F415RBT7 (PID 0x1049).

The images are Akai's copyrighted code, so they are not part of this repository. They are needed to
  - build OPENMPK3 (the image packer copies Akai's bootloader into every image, byte for byte), and
  - go back to the stock firmware at any time.

  python3 tools/get_stock_firmware.py              # downloads the official macOS updater (~10 MB) from Akai
  python3 tools/get_stock_firmware.py --zip FILE   # or use an updater zip you already downloaded
  python3 tools/get_stock_firmware.py --app PATH   # or a local .app bundle (or its zip) already on disk

Result: stock/MPKmini3_v1.26_STM32F070_pid0049.bin and stock/MPKmini3_v1.26_AT32F415_pid1049.bin,
each checked against its known SHA-256. Images that are already present and correct are left alone.
"""
import argparse, hashlib, io, os, sys, urllib.request, zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mpk_variants as V

URL = 'https://cdn.inmusicbrands.com/akai/mpk3mini/1_26/MPKmini3_Updater_v1.26.app.zip'
UPDATER = 'MPKmini3_Updater_v1.26.app'


def read_zip(data):
    """{variant key: image bytes} for every variant resource found in an updater zip."""
    out = {}
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        names = z.namelist()
        for v in V.VARIANTS.values():
            exact = f'{UPDATER}/Contents/Resources/{v.resource_name}'
            cand = [n for n in names if n == exact] or \
                   [n for n in names if n.endswith(f'Contents/Resources/{v.resource_name}')] or \
                   [n for n in names if n.rsplit('/', 1)[-1] == v.resource_name]
            if cand:
                out[v.key] = z.read(cand[0])
    return out


def read_app(path):
    """{variant key: image bytes} from an unpacked .app bundle (or its Contents/Resources directory)."""
    if os.path.isfile(path) and zipfile.is_zipfile(path):
        return read_zip(open(path, 'rb').read())
    for d in (os.path.join(path, 'Contents', 'Resources'), path):
        if os.path.isfile(os.path.join(d, 'STM.bin')) or os.path.isfile(os.path.join(d, 'AT.bin')):
            out = {}
            for v in V.VARIANTS.values():
                f = os.path.join(d, v.resource_name)
                if os.path.isfile(f):
                    out[v.key] = open(f, 'rb').read()
            return out
    sys.exit(f'{path} is not an MPKmini3_Updater_v1.26.app bundle or updater zip')


def up_to_date(v):
    try:
        return hashlib.sha256(open(v.stock_path, 'rb').read()).hexdigest() == v.stock_sha256
    except OSError:
        return False


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    src = ap.add_mutually_exclusive_group()
    src.add_argument('--zip', help='use a local copy of MPKmini3_Updater_v1.26.app.zip instead of downloading')
    src.add_argument('--app', help='use a local MPKmini3_Updater_v1.26.app bundle (or its zip) instead of downloading')
    a = ap.parse_args()
    todo = [v for v in V.VARIANTS.values() if not up_to_date(v)]
    if not todo:
        print('already there:', ', '.join(os.path.relpath(v.stock_path) for v in V.VARIANTS.values())); return
    if a.zip:
        images = read_zip(open(a.zip, 'rb').read())
        where = a.zip
    elif a.app:
        images = read_app(a.app)
        where = a.app
    else:
        print('downloading Akai MPK mini mk3 updater v1.26 from', URL)
        with urllib.request.urlopen(URL, timeout=60) as r:
            images = read_zip(r.read())
        where = URL
    for v in todo:
        img = images.get(v.key)
        if img is None:
            sys.exit(f'{v.resource_name} not found in {where} - is this the v1.26 MPKmini3 updater?')
        if hashlib.sha256(img).hexdigest() != v.stock_sha256:
            sys.exit(f'unexpected {v.resource_name} (SHA-256 mismatch) - refusing to use it')
        os.makedirs(os.path.dirname(v.stock_path), exist_ok=True)
        open(v.stock_path, 'wb').write(img)
        print('saved', os.path.relpath(v.stock_path), f'({len(img)} bytes, SHA-256 verified)')


if __name__ == '__main__':
    main()
