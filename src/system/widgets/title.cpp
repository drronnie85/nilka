#include "title.h"

#include "system/theme.h"

#include <math.h>

#include "system/screen.h"

namespace ui {

namespace {
constexpr float PI = 3.14159265f;
constexpr int32_t ARC_INSET = 46; // від краю кола до середини напису (статусбар — ззовні)
constexpr float MAX_SPAN = 110.0f; // градусів дуги найбільше
const lv_font_t* const FONT = &lv_font_montserrat_20;

uint32_t utf8Next(const char* s, size_t& i) {
    const uint8_t c = uint8_t(s[i]);
    int n = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
    uint32_t cp = n == 0 ? c : n == 1 ? (c & 0x1F) : n == 2 ? (c & 0x0F) : (c & 0x07);
    i++;
    while (n-- > 0 && s[i])
        cp = (cp << 6) | (uint8_t(s[i++]) & 0x3F);
    return cp;
}

std::vector<uint32_t> decode(const std::string& s) {
    std::vector<uint32_t> v;
    for (size_t i = 0; i < s.size();)
        v.push_back(utf8Next(s.c_str(), i));
    return v;
}
} // namespace

Title::Title(lv_obj_t* parent) : round(screen().round) {
    box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
    if (round) {
        // На весь батьківський об'єкт (коло), але без вводу: лише малює літери
        lv_obj_add_flag(box, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_set_size(box, lv_pct(100), lv_pct(100));
        lv_obj_center(box);
        lv_obj_add_event_cb(box, onDraw, LV_EVENT_DRAW_MAIN, this);
        lv_obj_add_event_cb(box, [](lv_event_t* e) { // розмір відомий після розкладки
            static_cast<Title*>(lv_event_get_user_data(e))->layoutArc();
        }, LV_EVENT_SIZE_CHANGED, this);
    } else {
        lv_obj_set_size(box, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(box, theme::surface2(), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(box, 6, 0);
        lv_obj_set_style_pad_hor(box, 10, 0);
        lv_obj_set_style_pad_ver(box, 4, 0);
        lv_obj_set_style_border_side(box, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(box, 2, 0);
        lv_obj_set_style_border_color(box, lv_theme_get_color_primary(box), 0);
        label = lv_label_create(box);
        lv_obj_set_width(label, lv_pct(100));
        lv_obj_set_style_text_font(label, FONT, 0);
        lv_label_set_text(label, "");
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT); // після першого set_text (баг LVGL 9.3)
    }
}

void Title::set(const char* text) {
    const std::string t = text ? text : "";
    if (t == txt)
        return;
    txt = t;
    if (txt.empty()) {
        lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(box, LV_OBJ_FLAG_HIDDEN);
    if (label) {
        lv_label_set_text(label, txt.c_str());
    } else {
        layoutArc();
        lv_obj_invalidate(box);
    }
}

void Title::layoutArc() {
    letters.clear();
    if (txt.empty())
        return;
    lv_obj_update_layout(box);
    const int32_t w = lv_obj_get_width(box), h = lv_obj_get_height(box);
    const float r = float(LV_MIN(w, h) / 2 - ARC_INSET);
    if (r <= 0)
        return;
    std::vector<uint32_t> cps = decode(txt);
    auto widthOf = [](const std::vector<uint32_t>& v) {
        float t = 0;
        for (uint32_t c : v)
            t += lv_font_get_glyph_width(FONT, c, 0);
        return t;
    };
    const float maxLen = r * MAX_SPAN * PI / 180.0f;
    if (widthOf(cps) > maxLen) { // скорочуємо з "..."
        const std::vector<uint32_t> dots = {'.', '.', '.'};
        const float dw = widthOf(dots);
        while (!cps.empty() && widthOf(cps) + dw > maxLen)
            cps.pop_back();
        while (!cps.empty() && cps.back() == ' ')
            cps.pop_back();
        cps.insert(cps.end(), dots.begin(), dots.end());
    }
    // Угорі кола: зліва направо — за годинниковою (кут росте), літери головою назовні; базова лінія — на пів
    // висоти великої літери ближче до центру, щоб рядок був по центру радіуса
    const float cap = float(FONT->line_height - FONT->base_line) * 0.72f;
    const float rb = r - cap / 2;
    float pos = -widthOf(cps) / 2;
    for (uint32_t ch : cps) {
        const float gw = float(lv_font_get_glyph_width(FONT, ch, 0));
        const float a = (270.0f + (pos + gw / 2) / r * 180.0f / PI) * PI / 180.0f;
        pos += gw;
        letters.push_back({ch, rb * cosf(a), rb * sinf(a), int32_t(lroundf((a * 180.0f / PI + 90.0f) * 10.0f))});
    }
}

void Title::onDraw(lv_event_t* e) {
    auto* t = static_cast<Title*>(lv_event_get_user_data(e));
    if (t->letters.empty())
        return;
    lv_layer_t* layer = lv_event_get_layer(e);
    lv_area_t c;
    lv_obj_get_coords(t->box, &c);
    const float cx = c.x1 + lv_area_get_width(&c) / 2.0f, cy = c.y1 + lv_area_get_height(&c) / 2.0f;
    for (const Letter& l : t->letters) {
        lv_draw_letter_dsc_t d;
        lv_draw_letter_dsc_init(&d);
        d.unicode = l.ch;
        d.font = FONT;
        d.color = theme::text();
        d.opa = LV_OPA_70;
        d.rotation = l.rot;
        const lv_point_t p = {int32_t(lroundf(cx + l.x)), int32_t(lroundf(cy + l.y))};
        lv_draw_letter(layer, &d, &p);
    }
}

} // namespace ui
