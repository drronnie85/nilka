#!/usr/bin/env python3
"""Font for a nilka theme (fonts = {...} in theme.lua) from a TTF/OTF, a BDF or a u8g2 C array.

  python tools/mkfont.py OUT.fnt SIZE FONT.ttf                 anti-aliased (4 bits per pixel); needs Pillow
  python tools/mkfont.py OUT.fnt SIZE FONT.bdf [--scale N]     bitmap font, each pixel N x N
  python tools/mkfont.py OUT.fnt SIZE u8g2_fonts.c:NAME [--scale N]

SIZE is the interface size the font replaces: 14, 20, 28 or 48. Glyphs the font lacks (icons...) come from Montserrat.
File (little endian): "NFNT" ver=1 bpp size 0, i16 ascent, i16 descent, u16 count, u16 0, then count entries sorted by code
{u32 code, u16 advance * 16, i8 left, i8 bottom, u8 w, u8 h, u16 0, u32 offset} and the bitmaps (rows padded to a byte,
most significant bit first); offsets are from the start of the bitmaps.
"""
import argparse
import re
import struct
import sys

CODES = [*range(0x20, 0x7F), *range(0xA0, 0x100), *range(0x400, 0x460), 0x490, 0x491, 0x2013, 0x2014, *range(0x2018, 0x201F),
         0x2022, 0x2026, 0x2116, 0x20AC]


def c_bytes(text, name):
    """Bytes of `const uint8_t NAME[..] = "..." "...";`"""
    m = re.search(r'\b' + re.escape(name) + r'\[\d*\][^=]*=\s*', text)
    if not m:
        sys.exit(f'{name}: not found')
    out, i = bytearray(), m.end()
    simple = {'n': 10, 'r': 13, 't': 9, 'a': 7, 'b': 8, 'f': 12, 'v': 11, '\\': 92, '"': 34, "'": 39, '?': 63}
    while text[i] != ';':
        if text[i] != '"':
            i += 1
            continue
        i += 1
        while text[i] != '"':
            if text[i] != '\\':
                out.append(ord(text[i]))
                i += 1
                continue
            o = re.compile(r'\\([0-7]{1,3})').match(text, i)
            h = re.compile(r'\\x([0-9a-fA-F]+)').match(text, i)
            if o:
                out.append(int(o[1], 8))
                i = o.end()
            elif h:
                out.append(int(h[1], 16))
                i = h.end()
            else:
                out.append(simple[text[i + 1]])
                i += 2
        i += 1
    return bytes(out) + b'\0'  # the string's own terminator


def from_u8g2(data):
    """-> ascent, descent, {code: (advance, left, bottom, rows)}; rows are lists of 0/1"""
    b0, b1, bw, bh, bx, by, bd = data[2:9]
    signed = lambda v: v - 256 if v > 127 else v
    word = lambda p: data[p] << 8 | data[p + 1]
    glyphs = {}

    def decode(code, p):
        pos = p * 8

        def bits(n):
            nonlocal pos
            v = 0
            for k in range(n):
                v |= (data[pos >> 3] >> (pos & 7) & 1) << k
                pos += 1
            return v

        w, h = bits(bw), bits(bh)
        x, y, adv = (bits(n) - (1 << n - 1) for n in (bx, by, bd))
        px = []
        while len(px) < w * h:
            zeros, ones = bits(b0), bits(b1)
            while True:
                px += [0] * zeros + [1] * ones
                if not bits(1):
                    break
        glyphs[code] = (adv, x, y, [px[r * w:(r + 1) * w] for r in range(h)])

    p = 23
    while data[p + 1]:
        decode(data[p], p + 2)
        p += data[p + 1]
    table = p = 23 + word(21)
    p += word(table)  # the first block; blocks follow each other
    while word(p):
        decode(word(p), p + 3)
        p += data[p + 2]
    return signed(data[10]) + signed(data[12]), -signed(data[12]), glyphs


def from_bdf(text):
    glyphs, ascent, descent = {}, 0, 0
    for k, v in re.findall(r'^(FONT_ASCENT|FONT_DESCENT) (-?\d+)', text, re.M):
        ascent, descent = (int(v), descent) if k == 'FONT_ASCENT' else (ascent, int(v))
    for c in re.findall(r'^STARTCHAR.*?^ENDCHAR', text, re.M | re.S):
        code = int(re.search(r'^ENCODING (-?\d+)', c, re.M)[1])
        adv = int(re.search(r'^DWIDTH (-?\d+)', c, re.M)[1])
        w, h, x, y = map(int, re.search(r'^BBX (\d+) (\d+) (-?\d+) (-?\d+)', c, re.M).groups())
        rows = [[int(b) for b in bin(int(r, 16))[2:].zfill(len(r) * 4)[:w]] for r in c.split('BITMAP')[1].split()[:h]]
        glyphs[code] = (adv, x, y, rows)
    return ascent, descent, glyphs


def from_ttf(path, size):
    from PIL import Image, ImageDraw, ImageFont
    font = ImageFont.truetype(path, size)
    missing = font.getmask('\U0010FFFF').getbbox(), bytes(font.getmask('\U0010FFFF'))
    ascent, descent = font.getmetrics()
    glyphs = {}
    for code in CODES:
        ch = chr(code)
        mask = font.getmask(ch)
        if code > 0x7F and (mask.getbbox(), bytes(mask)) == missing and mask.getbbox():
            continue
        l, t, r, b = font.getbbox(ch, anchor='ls')
        w, h = r - l, b - t
        img = Image.new('L', (max(w, 1), max(h, 1)))
        ImageDraw.Draw(img).text((-l, -t), ch, font=font, fill=255, anchor='ls')
        px = img.tobytes()
        rows = [[(px[y * img.width + x] + 8) // 17 for x in range(w)] for y in range(h)]
        glyphs[code] = (font.getlength(ch), l, -b, rows)
    return ascent, descent, glyphs


def trim(g):
    """Cut empty rows and columns"""
    adv, x, y, rows = g
    while rows and not any(rows[0]):
        rows = rows[1:]
    while rows and not any(rows[-1]):
        rows, y = rows[:-1], y + 1
    while rows and not any(r[0] for r in rows):
        rows, x = [r[1:] for r in rows], x + 1
    while rows and not any(r[-1] for r in rows):
        rows = [r[:-1] for r in rows]
    return (adv, x, y, rows) if rows else (adv, 0, 0, [])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('out')
    ap.add_argument('size', type=int, choices=(14, 20, 28, 48))
    ap.add_argument('font')
    ap.add_argument('--scale', type=int, default=1)
    a = ap.parse_args()
    src, _, name = a.font.rpartition('.c:')
    if src:
        ascent, descent, glyphs = from_u8g2(c_bytes(open(src + '.c', encoding='latin-1').read(), name))
        bpp = 1
    elif a.font.lower().endswith('.bdf'):
        ascent, descent, glyphs = from_bdf(open(a.font, encoding='latin-1').read())
        bpp = 1
    else:
        ascent, descent, glyphs = from_ttf(a.font, a.size)
        bpp = 4
    k = a.scale
    table, bitmaps = b'', bytearray()
    codes = [c for c in CODES if c in glyphs]
    for code in codes:
        adv, x, y, rows = trim(glyphs[code])
        rows = [[v for v in r for _ in range(k)] for r in rows for _ in range(k)]
        table += struct.pack('<IHbbBBHI', code, round(adv * k * 16), x * k, y * k, len(rows[0]) if rows else 0, len(rows), 0,
                             len(bitmaps))
        for r in rows:
            v = 0
            for px in r:
                v = v << bpp | px
            n = (len(r) * bpp + 7) // 8
            bitmaps += (v << n * 8 - len(r) * bpp).to_bytes(n, 'big')
    head = b'NFNT' + struct.pack('<BBBBhhHH', 1, bpp, a.size, 0, ascent * k, descent * k, len(codes), 0)
    with open(a.out, 'wb') as f:
        f.write(head + table + bitmaps)
    missing = [c for c in CODES if c not in glyphs]
    print(f'{a.out}: {len(codes)} glyphs, {len(head + table + bitmaps)} bytes, ascent {ascent * k}, descent {descent * k};',
          'missing:', ' '.join(f'{c:X}' for c in missing) or '-')


if __name__ == '__main__':
    main()
