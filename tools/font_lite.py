#!/usr/bin/env python3
"""Шрифт 48 для плат без PSRAM: той самий, але гліфи стиснено без втрат (RLE LVGL, LV_FONT_FMT_TXT_COMPRESSED) — 187 -> 75 КБ.

    python tools/font_lite.py   # після tools/gen_fonts.sh

src/system/fonts/lv_font_montserrat_48.c -> lv_font_montserrat_48_lite.c; котрий з двох збирається, вирішує include/lv_conf.h.
Розпаковує сам LVGL, гліф за гліфом, у буфер, який і так має. Меншим розмірам не варто: їх малюють увесь час, а виграш малий.
"""
import pathlib
import re

FONTS = pathlib.Path(__file__).resolve().parents[1] / "src/system/fonts"


class Bits:
    def __init__(self, data=b""):
        self.bits, self.pos = [b >> i & 1 for b in data for i in range(7, -1, -1)], 0

    def put(self, v, n):
        self.bits += [v >> i & 1 for i in range(n - 1, -1, -1)]

    def get(self, n):
        v = 0
        for b in self.bits[self.pos:self.pos + n]:
            v = v << 1 | b
        self.pos += n
        return v

    def bytes(self):
        b = self.bits + [0] * (-len(self.bits) % 8)
        return bytes(int("".join(map(str, b[i:i + 8])), 2) for i in range(0, len(b), 8))


def pack(px):
    """Як читає rle_next у lv_font_fmt_txt.c: піксель 4 біти; два однакові поспіль — далі біт на повтор, після 11-го — лічильник."""
    w, i, prev = Bits(), 0, None
    while i < len(px):
        w.put(px[i], 4)
        if px[i] != prev:
            prev = px[i]
            i += 1
            continue
        i += 1
        for n in range(1, 12):
            if i == len(px):
                break
            if px[i] != prev:
                w.put(0, 1)
                w.put(px[i], 4)
                prev = px[i]
                i += 1
                break
            w.put(1, 1)
            if n < 11:
                i += 1
                continue
            run = 1  # цей піксель і ще run - 1 таких самих, далі — звичайний
            while run < 63 and i + run < len(px) and px[i + run] == prev:
                run += 1
            w.put(run, 6)
            i += run
            if i < len(px):
                w.put(px[i], 4)
                prev = px[i]
                i += 1
    return w.bytes()


def unpack(data, n):
    r, out, state, prev, count = Bits(data), [], 0, 0, 0
    for _ in range(n):
        if state == 0:
            first = r.pos == 0
            v = r.get(4)
            if not first and v == prev:
                count, state = 0, 1
            prev = v
        elif state == 1:
            count += 1
            if r.get(1):
                v = prev
                if count == 11:
                    count = r.get(6)
                    state = 2 if count else 0
                    if not count:
                        v = prev = r.get(4)
            else:
                v = prev = r.get(4)
                state = 0
        else:
            v, count = prev, count - 1
            if not count:
                v = prev = r.get(4)
                state = 0
        out.append(v)
    return out


def main():
    src = FONTS / "lv_font_montserrat_48.c"
    s = src.read_text(encoding="utf-8")
    at = s.index("static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {")
    end = s.index("};", at)
    raw = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]+)", re.sub(r"/\*.*?\*/", "", s[at:end], flags=re.S)))
    out = bytearray()

    def glyph(m):
        idx, w, h = int(m[1]), int(m[3]), int(m[4])
        px = [raw[idx + k // 2] >> (0 if k % 2 else 4) & 15 for k in range(w * h)]
        pre = px[:w] + [px[k] ^ px[k - w] for k in range(w, w * h)]  # рядок — різниця з попереднім
        data = pack(pre)
        assert unpack(data, w * h) == pre
        here = len(out)
        out.extend(data)
        return f".bitmap_index = {here}, .adv_w = {m[2]}, .box_w = {w}, .box_h = {h}"

    tail = re.sub(r"\.bitmap_index = (\d+), \.adv_w = (\d+), \.box_w = (\d+), \.box_h = (\d+)", glyph, s[end:])
    out.append(0)  # декодер зазирає на байт далі
    assert tail.count(".bitmap_format = 0,") == 1
    tail = tail.replace(".bitmap_format = 0,", ".bitmap_format = LV_FONT_FMT_TXT_COMPRESSED,")
    rows = "\n".join("    " + ", ".join(map(str, out[i:i + 32])) + "," for i in range(0, len(out), 32))
    head = s[:at].replace("/*******", "// Згенеровано tools/font_lite.py з lv_font_montserrat_48.c — не редагувати\n/*******", 1)
    text = head + s[at:s.index("\n", at) + 1] + rows + "\n" + tail
    text = text.replace("NILKA_FONT_MONTSERRAT_48", "NILKA_FONT_MONTSERRAT_48_LITE")
    (FONTS / "lv_font_montserrat_48_lite.c").write_text(text, encoding="utf-8", newline="\n")
    print(f"{len(raw)} -> {len(out)} bytes")


if __name__ == "__main__":
    main()
