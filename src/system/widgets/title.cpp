#include "title.h"
#include "system/simtext.h"

#include "system/theme.h"

#include <math.h>

#include <lvgl.h>
#include "src/core/lv_refr_private.h"
#include "src/display/lv_display_private.h"
#include "src/draw/lv_draw_private.h"

#include "system/screen.h"

namespace ui {

namespace {
constexpr float PI = 3.14159265f;
constexpr int32_t ARC_INSET = 46; // від краю кола до середини напису (статусбар — ззовні)
constexpr float MAX_SPAN = 110.0f; // градусів дуги найбільше
#define FONT ui::theme::font(20) // у темі може бути свій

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

Title::~Title() {
    if (box) { // об'єкт ще живий — малювати йому вже нічого
        lv_obj_remove_event_cb_with_user_data(box, nullptr, this);
        simText(box, nullptr);
    }
    if (mask)
        lv_draw_buf_destroy(mask);
}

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
        simText(box, &txt);
        lv_obj_add_event_cb(box, onDraw, LV_EVENT_DRAW_MAIN, this);
        lv_obj_add_event_cb(box, [](lv_event_t* e) {
            static_cast<Title*>(lv_event_get_user_data(e))->box = nullptr;
        }, LV_EVENT_DELETE, this);
        lv_obj_add_event_cb(box, [](lv_event_t* e) { // розмір відомий після розкладки
            static_cast<Title*>(lv_event_get_user_data(e))->layoutArc();
        }, LV_EVENT_SIZE_CHANGED, this);
    } else {
        lv_obj_set_size(box, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(box, 10, 0);
        lv_obj_set_style_pad_ver(box, NILKA_DISPLAY_SMALL ? 1 : 4, 0);
        lv_obj_set_style_border_side(box, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(box, NILKA_DISPLAY_SMALL ? 1 : 2, 0);
        lv_obj_set_style_border_color(box, lv_theme_get_color_primary(box), 0);
        label = lv_label_create(box);
        lv_obj_set_width(label, lv_pct(100));
        lv_obj_set_style_text_font(label, FONT, 0);
        lv_label_set_text(label, "");
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT); // після першого set_text (баг LVGL 9.3)
    }
}

std::unique_ptr<Title> dialogTitle(lv_obj_t* scr, lv_obj_t* column, const std::string& text) {
    if (text.empty())
        return nullptr;
    std::unique_ptr<Title> t;
    if (screen().round) {
        t = std::make_unique<Title>(scr);
        // Дуга заходить у верх вписаного квадрата (safe) на ~висоту рядка
        lv_obj_set_style_pad_top(column, lv_obj_get_style_pad_top(column, LV_PART_MAIN) + 24, 0);
    } else {
        t = std::make_unique<Title>(column);
        lv_obj_move_to_index(t->obj(), 0);
    }
    t->set(text.c_str());
    return t;
}

void Title::set(const char* text) {
    const std::string t = text ? text : "";
    if (t == txt || !box)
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
    // Спершу розкладка: вона шле SIZE_CHANGED — вкладений виклик цієї ж функції, і маска, створена ним, губилась би
    // (так кожне відкрите меню втрачало 5-13 КБ)
    lv_obj_update_layout(box);
    letters.clear();
    if (mask)
        lv_draw_buf_destroy(mask);
    mask = nullptr;
    if (txt.empty())
        return;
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
    if (!NILKA_LITE)
        renderMask();
}

void Title::renderMask() {
    const float cx = float(lv_obj_get_width(box)) / 2, cy = float(lv_obj_get_height(box)) / 2;
    const float pad = float(FONT->line_height);
    float x1 = 1e6f, y1 = 1e6f, x2 = -1e6f, y2 = -1e6f;
    for (const Letter& l : letters) {
        x1 = LV_MIN(x1, cx + l.x - pad);
        x2 = LV_MAX(x2, cx + l.x + pad);
        y1 = LV_MIN(y1, cy + l.y - pad);
        y2 = LV_MAX(y2, cy + l.y + pad);
    }
    const lv_area_t a = {LV_MAX(0, int32_t(x1)), LV_MAX(0, int32_t(y1)), int32_t(x2), int32_t(y2)};
    const int32_t w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    lv_draw_buf_t* shot = lv_draw_buf_create(uint32_t(w), uint32_t(h), LV_COLOR_FORMAT_ARGB8888, 0);
    if (!shot)
        return;
    lv_draw_buf_clear(shot, nullptr);
    // Окремий шар, як у lv_snapshot
    lv_display_t* disp = lv_obj_get_display(box);
    lv_display_t* oldDisp = lv_refr_get_disp_refreshing();
    lv_layer_t* oldHead = disp->layer_head;
    lv_layer_t layer;
    lv_layer_init(&layer);
    layer.draw_buf = shot;
    layer.buf_area = layer._clip_area = layer.phy_clip_area = a;
    layer.color_format = LV_COLOR_FORMAT_ARGB8888;
    disp->layer_head = &layer;
    lv_refr_set_disp_refreshing(disp);
    for (const Letter& l : letters) {
        lv_draw_letter_dsc_t d;
        lv_draw_letter_dsc_init(&d);
        d.unicode = l.ch;
        d.font = FONT;
        d.color = lv_color_white();
        d.rotation = l.rot;
        const lv_point_t p = {int32_t(lroundf(cx + l.x)), int32_t(lroundf(cy + l.y))};
        lv_draw_letter(&layer, &d, &p);
    }
    while (layer.draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    disp->layer_head = oldHead;
    lv_refr_set_disp_refreshing(oldDisp);

    mask = lv_draw_buf_create(uint32_t(w), uint32_t(h), LV_COLOR_FORMAT_A8, 0);
    if (mask)
        for (int32_t y = 0; y < h; y++) {
            const uint8_t* in = shot->data + y * int32_t(shot->header.stride);
            uint8_t* out = mask->data + y * int32_t(mask->header.stride);
            for (int32_t x = 0; x < w; x++)
                out[x] = in[x * 4 + 3];
        }
    maskX = a.x1;
    maskY = a.y1;
    lv_draw_buf_destroy(shot);
}

void Title::onDraw(lv_event_t* e) {
    auto* t = static_cast<Title*>(lv_event_get_user_data(e));
    lv_area_t c;
    lv_obj_get_coords(t->box, &c);
    if (NILKA_LITE) { // знімок рядка — ~100 КБ: без PSRAM повертаємо літери щокадру
        const float cx = float(lv_obj_get_width(t->box)) / 2, cy = float(lv_obj_get_height(t->box)) / 2;
        for (const Letter& l : t->letters) {
            lv_draw_letter_dsc_t d;
            lv_draw_letter_dsc_init(&d);
            d.unicode = l.ch;
            d.font = FONT;
            d.color = theme::text();
            d.opa = LV_OPA_70;
            d.rotation = l.rot;
            const lv_point_t p = {c.x1 + int32_t(lroundf(cx + l.x)), c.y1 + int32_t(lroundf(cy + l.y))};
            lv_draw_letter(lv_event_get_layer(e), &d, &p);
        }
        return;
    }
    if (!t->mask)
        return;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = t->mask;
    d.recolor = theme::text();
    d.opa = LV_OPA_70;
    const int32_t x = c.x1 + t->maskX, y = c.y1 + t->maskY;
    const lv_area_t a = {x, y, x + int32_t(t->mask->header.w) - 1, y + int32_t(t->mask->header.h) - 1};
    lv_draw_image(lv_event_get_layer(e), &d, &a);
}

} // namespace ui
