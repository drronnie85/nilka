#include "colorpicker.h"

#include <lvgl.h>

#include <stdio.h>
#include <stdlib.h>

#include "system/appmanager.h"
#include "system/i18n.h"
#include "system/ui.h"
#include "system/theme.h"

namespace ui {

namespace {

enum { H, S, V, N_BARS };

class ColorPickerApp : public App {
public:
    ColorPickerApp(std::string title, uint32_t rgb, ColorCallback cb) : App("color"), title(std::move(title)), cb(std::move(cb)), initial(rgb & 0xFFFFFF) {
        const lv_color_hsv_t hsv = lv_color_rgb_to_hsv(uint8_t(rgb >> 16), uint8_t(rgb >> 8), uint8_t(rgb));
        val[H] = hsv.h;
        val[S] = hsv.s;
        val[V] = hsv.v;
    }

protected:
    void onCreate() override {
        lv_obj_t* root = content();
        lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(root, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(root, 6, 0);

        // Зразок: назва і #RRGGBB його ж кольором тексту (чорний / білий за яскравістю)
        swatch = lv_obj_create(root);
        lv_obj_remove_style_all(swatch);
        lv_obj_set_size(swatch, lv_pct(100), 56);
        lv_obj_set_style_radius(swatch, 14, 0);
        lv_obj_set_style_bg_opa(swatch, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(swatch, 2, 0);
        lv_obj_set_style_border_color(swatch, lv_color_hex(0x606870), 0);
        lv_obj_set_flex_flow(swatch, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(swatch, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(swatch, LV_OBJ_FLAG_SCROLLABLE);
        titleLbl = lv_label_create(swatch);
        lv_label_set_text(titleLbl, title.c_str());
        lv_obj_set_style_text_font(titleLbl, ui::theme::font(14), 0);
        hexLbl = lv_label_create(swatch);
        lv_obj_set_style_text_font(hexLbl, ui::theme::font(20), 0);

        for (int i = 0; i < N_BARS; i++)
            makeBar(root, i);

        ok = lv_button_create(root);
        lv_obj_set_size(ok, lv_pct(50), 40);
        lv_obj_set_style_radius(ok, 20, 0);
        lv_obj_set_style_shadow_width(ok, 0, 0);
        lv_obj_set_style_outline_width(ok, 3, LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_color(ok, lv_color_white(), LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_pad(ok, 2, LV_STATE_FOCUS_KEY);
        lv_obj_t* l = lv_label_create(ok);
        lv_label_set_text(l, "OK");
        lv_obj_set_style_text_font(l, ui::theme::font(20), 0);
        lv_obj_center(l);
        lv_obj_add_event_cb(ok, [](lv_event_t* e) {
            static_cast<ColorPickerApp*>(lv_event_get_user_data(e))->answer();
        }, LV_EVENT_CLICKED, this);

        update();
        lv_group_focus_obj(slider[H]);
    }

    // Енкодер / ←→ змінюють вибрану смугу; на «OK» енкодер переводить фокус (далі — LVGL)
    bool onEvent(const nilka::Event& e) override {
        const lv_obj_t* f = lv_group_get_focused(group());
        int bar = -1;
        for (int i = 0; i < N_BARS; i++)
            if (slider[i] == f)
                bar = i;
        if (bar < 0)
            return false;
        int d = 0;
        if (e.type == nilka::EventType::Rotate)
            d = e.delta;
        else if ((e.type == nilka::EventType::KeyDown || e.type == nilka::EventType::KeyRepeat) &&
                 (e.key == nilka::Key::Left || e.key == nilka::Key::Right))
            d = e.key == nilka::Key::Right ? 1 : -1;
        if (d == 0)
            return false;
        if (abs(d) > 1)
            d *= 2; // швидке обертання — більші кроки
        if (bar == H) {
            val[H] = uint16_t(((int(val[H]) + d * 4) % 360 + 360) % 360); // відтінок — по колу
        } else {
            int v = int(val[bar]) + d * 2;
            val[bar] = uint8_t(v < 0 ? 0 : v > 100 ? 100 : v);
        }
        lv_slider_set_value(slider[bar], int32_t(val[bar]), LV_ANIM_OFF);
        changed = true;
        update();
        return true;
    }

private:
    // Смуга: тло-градієнт (обрізане по радіусу) і поверх прозорий lv_slider з білою ручкою
    void makeBar(lv_obj_t* parent, int i) {
        lv_obj_t* row = lv_obj_create(parent);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, lv_pct(100), 26);
        lv_obj_set_style_pad_hor(row, 12, 0); // місце для ручки на краях
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t* bg = lv_obj_create(row);
        lv_obj_remove_style_all(bg);
        lv_obj_set_size(bg, lv_pct(100), 14);
        lv_obj_center(bg);
        lv_obj_set_style_radius(bg, 7, 0);
        lv_obj_set_style_clip_corner(bg, true, 0);
        lv_obj_remove_flag(bg, LV_OBJ_FLAG_CLICKABLE);
        if (i == H) {
            // Веселка — 6 відрізків з двоточковим градієнтом (LV_GRADIENT_MAX_STOPS = 2)
            lv_obj_set_flex_flow(bg, LV_FLEX_FLOW_ROW);
            for (int k = 0; k < 6; k++) {
                lv_obj_t* seg = lv_obj_create(bg);
                lv_obj_remove_style_all(seg);
                lv_obj_set_height(seg, lv_pct(100));
                lv_obj_set_flex_grow(seg, 1);
                lv_obj_set_style_bg_opa(seg, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(seg, lv_color_hsv_to_rgb(uint16_t(k * 60), 100, 100), 0);
                lv_obj_set_style_bg_grad_color(seg, lv_color_hsv_to_rgb(uint16_t((k + 1) * 60 % 360), 100, 100), 0);
                lv_obj_set_style_bg_grad_dir(seg, LV_GRAD_DIR_HOR, 0);
                lv_obj_remove_flag(seg, LV_OBJ_FLAG_CLICKABLE);
            }
        } else {
            lv_obj_set_style_bg_opa(bg, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_grad_dir(bg, LV_GRAD_DIR_HOR, 0);
            grad[i] = bg;
        }

        lv_obj_t* s = lv_slider_create(row);
        lv_obj_remove_style_all(s);
        lv_obj_set_size(s, lv_pct(100), 14);
        lv_obj_center(s);
        lv_obj_set_ext_click_area(s, 8);
        lv_slider_set_range(s, 0, i == H ? 359 : 100);
        lv_slider_set_value(s, int32_t(val[i]), LV_ANIM_OFF);
        lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_KNOB);
        lv_obj_set_style_bg_color(s, lv_color_white(), LV_PART_KNOB);
        lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_KNOB);
        lv_obj_set_style_pad_all(s, 3, LV_PART_KNOB);
        lv_obj_set_style_border_width(s, 2, LV_PART_KNOB);
        lv_obj_set_style_border_color(s, lv_color_hex(0x303438), LV_PART_KNOB);
        // Вибрана смуга (енкодер / кнопки змінюють її) — більша ручка з блакитною рамкою
        lv_obj_set_style_pad_all(s, 6, LV_PART_KNOB | LV_STATE_FOCUSED);
        lv_obj_set_style_border_width(s, 3, LV_PART_KNOB | LV_STATE_FOCUSED);
        lv_obj_set_style_border_color(s, lv_color_hex(0x2196F3), LV_PART_KNOB | LV_STATE_FOCUSED);
        lv_obj_add_event_cb(s, [](lv_event_t* e) {
            auto* self = static_cast<ColorPickerApp*>(lv_event_get_user_data(e));
            lv_obj_t* t = lv_event_get_target_obj(e);
            for (int k = 0; k < N_BARS; k++)
                if (self->slider[k] == t) {
                    const int32_t v = lv_slider_get_value(t);
                    if (k == H)
                        self->val[H] = uint16_t(v);
                    else
                        self->val[k] = uint8_t(v);
                }
            self->changed = true;
            self->update();
        }, LV_EVENT_VALUE_CHANGED, this);
        slider[i] = s;
    }

    // Поки нічого не крутили — рівно початковий колір (HSV з цілими S/V його округлює)
    uint32_t rgb() const {
        if (!changed)
            return initial;
        return lv_color_to_u32(lv_color_hsv_to_rgb(val[H], uint8_t(val[S]), uint8_t(val[V]))) & 0xFFFFFF;
    }

    void update() {
        const uint32_t c = rgb();
        lv_obj_set_style_bg_color(swatch, lv_color_hex(c), 0);
        // Яскравість (ваги ~ BT.601) — текст чорний на світлому
        const uint32_t lum = ((c >> 16 & 0xFF) * 299 + (c >> 8 & 0xFF) * 587 + (c & 0xFF) * 114) / 1000;
        const lv_color_t txt = lum > 140 ? lv_color_black() : lv_color_white();
        lv_obj_set_style_text_color(titleLbl, txt, 0);
        lv_obj_set_style_text_color(hexLbl, txt, 0);
        char b[12];
        snprintf(b, sizeof(b), "#%06X", unsigned(c));
        lv_label_set_text(hexLbl, b);
        const uint16_t h = val[H];
        lv_obj_set_style_bg_color(grad[S], lv_color_hsv_to_rgb(h, 0, uint8_t(val[V])), 0);
        lv_obj_set_style_bg_grad_color(grad[S], lv_color_hsv_to_rgb(h, 100, uint8_t(val[V])), 0);
        lv_obj_set_style_bg_color(grad[V], lv_color_black(), 0);
        lv_obj_set_style_bg_grad_color(grad[V], lv_color_hsv_to_rgb(h, uint8_t(val[S]), 100), 0);
    }

    void answer() {
        if (answered)
            return;
        answered = true;
        ColorCallback f = cb;
        const uint32_t c = rgb();
        post([f, c] {
            if (f)
                f(c);
        });
        close();
    }

    std::string title;
    ColorCallback cb;
    uint32_t initial;
    bool changed = false;
    uint16_t val[N_BARS] = {}; // H 0..359, S і V 0..100
    bool answered = false;
    lv_obj_t* swatch = nullptr;
    lv_obj_t* titleLbl = nullptr;
    lv_obj_t* hexLbl = nullptr;
    lv_obj_t* ok = nullptr;
    lv_obj_t* slider[N_BARS] = {};
    lv_obj_t* grad[N_BARS] = {};
};

} // namespace

App* makeColorPicker(std::string title, uint32_t rgb, ColorCallback onPick) {
    return new ColorPickerApp(std::move(title), rgb, std::move(onPick));
}

void pickColor(std::string title, uint32_t rgb, ColorCallback onPick) {
    AppManager::open(makeColorPicker(std::move(title), rgb, std::move(onPick)));
}

} // namespace ui
