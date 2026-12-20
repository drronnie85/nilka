#!/usr/bin/env python3
"""Скласти кілька PNG в один «контактний аркуш» — зручно дивитися серію знімків екрана.

    python tools/devtest/contact_sheet.py out.png shot1.png shot2.png ...
    python tools/devtest/contact_sheet.py out.png shots/*.png

Знімки лягають у ряд зліва направо з проміжком. Потрібен Pillow (`pip install pillow`).
"""
import sys

from PIL import Image


def main():
    if len(sys.argv) < 3:
        sys.exit("usage: contact_sheet.py OUT.png IN1.png [IN2.png ...]")
    out, paths = sys.argv[1], sys.argv[2:]
    ims = [Image.open(p).convert("RGB") for p in paths]
    gap = 6
    w = sum(im.width for im in ims) + gap * (len(ims) - 1)
    h = max(im.height for im in ims)
    sheet = Image.new("RGB", (w, h), (40, 40, 40))
    x = 0
    for im in ims:
        sheet.paste(im, (x, 0))
        x += im.width + gap
    sheet.save(out)
    print(f"{out}: {len(ims)} shots, {w}x{h}")


if __name__ == "__main__":
    main()
