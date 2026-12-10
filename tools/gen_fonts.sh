#!/bin/sh
# Шрифти Montserrat 14/20/28/48 з кирилицею + символи LVGL (FontAwesome) -> src/system/fonts.
# Потрібен lv_font_conv (npm i lv_font_conv); джерела шрифтів — зі складу LVGL (.pio/libdeps/knob/lvgl).
# Імена — як у вбудованих LVGL (lv_font_montserrat_N), ті вимкнено в include/lv_conf.h.
set -e
cd "$(dirname "$0")/.."
CONV=${LV_FONT_CONV:-lv_font_conv}
F=.pio/libdeps/knob/lvgl/scripts/built_in_font
# Латиниця + Latin-1 (° « » ©), кирилиця (з Ґґ), тире, лапки, •, …, №, €
RANGE="0x20-0x7E,0xA0-0xFF,0x400-0x45F,0x490-0x491,0x2013-0x2014,0x2018-0x201E,0x2022,0x2026,0x2116,0x20AC"
# Символи LV_SYMBOL_* (як у lvgl/scripts/built_in_font/built_in_font_gen.py)
SYMS="61441,61448,61451,61452,61453,61457,61459,61461,61465,61468,61473,61478,61479,61480,61502,61507,61512,61515,61516,61517,61521,61522,61523,61524,61543,61544,61550,61552,61553,61556,61559,61560,61561,61563,61587,61589,61636,61637,61639,61641,61664,61671,61674,61683,61724,61732,61787,61931,62016,62017,62018,62019,62020,62087,62099,62212,62189,62810,63426,63650"
mkdir -p src/system/fonts
for sz in 14 20 28 48; do
    out=src/system/fonts/lv_font_montserrat_$sz.c
    $CONV --bpp 4 --size $sz --font $F/Montserrat-Medium.ttf -r $RANGE \
        --font $F/FontAwesome5-Solid+Brands+Regular.woff -r $SYMS \
        --format lvgl --lv-include lvgl.h -o $out --force-fast-kern-format --no-compress
    # Свій прапорець замість LV_FONT_MONTSERRAT_N (той = 0, щоб не збирались вбудовані);
    # lv_font_conv 1.5 перевіряє LV_VERSION_CHECK(8, 0, 0) — для LVGL 9 це false; кешу гліфів у LVGL 9 немає
    sed -i -e 's/LV_FONT_MONTSERRAT_\([0-9]*\)/NILKA_FONT_MONTSERRAT_\1/g' \
        -e 's/LV_VERSION_CHECK(8, 0, 0)/LVGL_VERSION_MAJOR >= 8/' \
        -e '/lv_font_fmt_txt_glyph_cache_t cache;/d' -e '/\.cache = &cache/d' $out
done
