#!/usr/bin/env python3
"""Fixed-width fonts of the on-screen terminal: u8g2 C array (X11 misc-fixed, public domain) -> src/apps/terminal/termfonts.inc

  python tools/mkterm.py path/to/u8g2_fonts.c
"""
import os
import sys

from mkfont import c_bytes, from_u8g2

FONTS = [('6x12', 6, 12), ('8x13', 8, 13), ('10x20', 10, 20)]
CODES = [*range(0x21, 0x7F), *range(0xA1, 0x100), *range(0x401, 0x460), 0x490, 0x491,
         0x20AC, 0x20B4, 0x2116, 0x2190, 0x2191, 0x2192, 0x2193]

# Not in misc-fixed: rows of the glyph, the last one stands on the baseline
OWN = {
    ('6x12', 0x2116): '#.#... #.#.#. ###### ####.# ####.# ###### #.#.#. #.#...',
    ('8x13', 0x2116): '#..#.... ##.#.... ##.#.##. ####.##. #.##.... #.##.##. #..#.... #..#.... #..#....',
    ('10x20', 0x2116): '#...#..... ##..#..... ##..#..... #.#.#..##. #.#.#.#..# #.#.#.#..# #..##.#..# #..##..##. #..##..... '
                       '#...#.#### #...#..... #...#..... #...#.....',
    ('8x13', 0x20B4): '.####... #....#.. .....#.. ####### ...#.... ####### .#...... .#....#. ..####..',
    ('10x20', 0x20B4): '..####.... .#....#... #......#.. .......#.. .......#.. ########## .....#.... ....#..... ########## '
                       '.#........ .#......#. ..#....#.. ...####...',
    ('10x20', 0x2190): '...#...... ..#....... .#........ #########. .#........ ..#....... ...#...... .......... ..........',
    ('10x20', 0x2192): '.....#.... ......#... .......#.. #########. .......#.. ......#... .....#.... .......... ..........',
    ('10x20', 0x2191): '....#..... ...###.... ..#.#.#... .#..#..#.. ....#..... ....#..... ....#..... ....#..... ....#.....',
    ('10x20', 0x2193): '....#..... ....#..... ....#..... ....#..... ....#..... .#..#..#.. ..#.#.#... ...###.... ....#.....',
}


def main():
    text = open(sys.argv[1], encoding='latin-1').read()
    out = ['// Згенеровано tools/mkterm.py з u8g2 (X11 misc-fixed, public domain). Не правити.']
    fonts = []
    for name, w, h in FONTS:
        ascent, _, glyphs = from_u8g2(c_bytes(text, f'u8g2_font_{name}_t_cyrillic'))
        glyphs = {**from_u8g2(c_bytes(text, f'u8g2_font_{name}_tf'))[2], **glyphs}  # Latin-1
        extra = from_u8g2(c_bytes(text, f'u8g2_font_{name}_' + ('te' if name == '10x20' else 't_symbols')))[2]
        glyphs = {**extra, **glyphs}
        for (font, code), art in OWN.items():
            if font == name:
                glyphs[code] = (w, 0, 0, [[ch == '#' for ch in r] for r in art.split()])
        codes, data = [], []
        for c in CODES:
            if c not in glyphs:
                continue
            _, left, bottom, rows = glyphs[c]
            cell = [0] * h
            for i, r in enumerate(rows):
                y = ascent - bottom - len(rows) + i
                for x, on in enumerate(r):
                    if on and 0 <= y < h and 0 <= x + left < w:
                        cell[y] |= 1 << (15 - x - left)
            codes.append(c)
            data += cell
        i = name.replace('x', '_')
        out.append(f'static const uint16_t CODES_{i}[] = {{{",".join(map(hex, codes))}}};')
        out.append(f'static const uint16_t BITS_{i}[] = {{')
        out += ['    ' + ','.join(map(hex, data[k:k + 20])) + ',' for k in range(0, len(data), 20)]
        out.append('};')
        fonts.append(f'    {{"{name}", {w}, {h}, {ascent}, {len(codes)}, CODES_{i}, BITS_{i}}},')
        print(name, len(codes), 'glyphs', len(data) * 2, 'bytes')
    out += ['static const TermFont FONTS[] = {', *fonts, '};', '']
    path = os.path.join(os.path.dirname(__file__), '..', 'src', 'apps', 'terminal', 'termfonts.inc')
    open(path, 'w', encoding='utf-8', newline='\n').write('\n'.join(out))


main()
