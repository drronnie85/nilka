#include "numberinput.h"

#include "system/theme.h"

#include <lvgl.h>

#include <math.h>
#include <stdio.h>

#include "system/appmanager.h"
#include "system/i18n.h"
#include "system/ui.h"

namespace ui {

namespace {

std::string fmt(double v, double step) {
    char b[32];
    // Знаків після коми — як у кроку (0.5 -> 1, 0.25 -> 2)
    int dec = 0;
    for (double s = step; dec < 4 && fabs(s - llround(s)) > 1e-9; s *= 10)
        dec++;
    snprintf(b, sizeof(b), "%.*f", dec, v);
    return b;
}

class NumberInputApp : public App {
public:
    NumberInputApp(std::string title, NumberSpec spec, NumberCallback cb)
        : App("number"), title(std::move(title)), spec(std::move(spec)), cb(std::move(cb)) {
        if (!(this->spec.step > 0))
            this->spec.step = 1;
        value = clamp(this->spec.value);
    }

protected:
    void onCreate() override {
        lv_obj_t* root = content();
        lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(root, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(root, 4, 0);
        // Підкладка: під шпалерами інакше не читається
        lv_obj_set_style_bg_color(root, theme::surface(), 0);
        lv_obj_set_style_bg_opa(root, LV_OPA_80, 0);
        lv_obj_set_style_radius(root, 24, 0);
        lv_obj_set_style_pad_all(root, 10, 0);
        lv_obj_add_flag(screen(), LV_OBJ_FLAG_CLICKABLE); // тап будь-де — OK
        lv_obj_add_event_cb(screen(), [](lv_event_t* e) {
            static_cast<NumberInputApp*>(lv_event_get_user_data(e))->answer();
        }, LV_EVENT_SHORT_CLICKED, this);

        lv_obj_t* t = lv_label_create(root);
        lv_label_set_text(t, title.c_str());
        lv_obj_set_style_text_font(t, &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_opa(t, LV_OPA_70, 0);

        valueLbl = lv_label_create(root);
        lv_obj_set_style_text_font(valueLbl, &lv_font_montserrat_48, 0);
        lv_obj_set_style_text_color(valueLbl, lv_theme_get_color_primary(root), 0);

        if (!spec.unit.empty()) {
            lv_obj_t* u = lv_label_create(root);
            lv_label_set_text(u, spec.unit.c_str());
            lv_obj_set_style_text_font(u, &lv_font_montserrat_20, 0);
        }
        if (spec.hasMin || spec.hasMax) {
            lv_obj_t* r = lv_label_create(root);
            const std::string range = (spec.hasMin ? fmt(spec.min, spec.step) : std::string("...")) + " - " +
                                      (spec.hasMax ? fmt(spec.max, spec.step) : std::string("..."));
            lv_label_set_text(r, range.c_str());
            lv_obj_set_style_text_font(r, &lv_font_montserrat_14, 0);
            lv_obj_set_style_text_opa(r, LV_OPA_60, 0);
        }
        if (!spec.help.empty()) {
            lv_obj_t* h = lv_label_create(root);
            lv_label_set_text(h, spec.help.c_str());
            lv_label_set_long_mode(h, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(h, lv_pct(100));
            lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_font(h, &lv_font_montserrat_14, 0);
            lv_obj_set_style_text_opa(h, LV_OPA_70, 0);
        }
        lv_obj_t* ok = lv_label_create(root);
        lv_label_set_text(ok, display().round ? ui::tr("Tap - OK") : ui::tr("A - OK"));
        lv_obj_set_style_text_font(ok, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_opa(ok, LV_OPA_50, 0);
        update();
    }

    bool onEvent(const nilka::Event& e) override {
        using nilka::EventType;
        using nilka::Key;
        int d = 0;
        if (e.type == EventType::Rotate) {
            d = e.delta;
            // Швидке обертання (кілька клацань за раз або підряд) — кроки більшають
            const uint32_t now = e.time;
            fast = now - lastRotate < 120 ? (fast < 40 ? fast + 1 : fast) : 0;
            lastRotate = now;
            const int mul = fast > 25 ? 100 : fast > 12 ? 10 : 1;
            d *= mul;
        } else if (e.type == EventType::KeyDown || e.type == EventType::KeyRepeat) {
            if (e.key == Key::Right)
                d = 1;
            else if (e.key == Key::Left)
                d = -1;
            else if (e.key == Key::Up)
                d = 10;
            else if (e.key == Key::Down)
                d = -10;
        }
        if (d != 0) {
            value = clamp(value + d * spec.step);
            update();
            return true;
        }
        if (e.action == nilka::Action::Activate) { // A або тап (LVGL-клік по екрану не доходить, якщо тапнули по підкладці)
            answer();
            return true;
        }
        return false;
    }

private:
    double clamp(double v) const {
        // Сітка кроку від min (або від 0)
        const double base = spec.hasMin ? spec.min : 0;
        v = base + llround((v - base) / spec.step) * spec.step;
        if (spec.hasMin && v < spec.min)
            v = spec.min;
        if (spec.hasMax && v > spec.max)
            v = spec.max;
        return v;
    }

    void update() {
        lv_label_set_text(valueLbl, fmt(value, spec.step).c_str());
        if (spec.onChange)
            spec.onChange(value);
    }

    void onDestroy() override {
        // Перегляд наживо (яскравість): Back лишає вибране — як повзунок в Android (зберегти через колбек)
        if (!answered && spec.onChange) {
            NumberCallback f = cb;
            const double v = value;
            post([f, v] {
                if (f)
                    f(v);
            });
        }
    }

    void answer() {
        if (answered)
            return;
        answered = true;
        NumberCallback f = cb;
        const double v = value;
        post([f, v] {
            if (f)
                f(v);
        });
        close();
    }

    std::string title;
    NumberSpec spec;
    NumberCallback cb;
    double value = 0;
    bool answered = false;
    uint32_t lastRotate = 0;
    int fast = 0;
    lv_obj_t* valueLbl = nullptr;
};

} // namespace

App* makeNumberInput(std::string title, NumberSpec spec, NumberCallback onDone) {
    return new NumberInputApp(std::move(title), std::move(spec), std::move(onDone));
}

void pickNumber(std::string title, NumberSpec spec, NumberCallback onDone) {
    AppManager::open(makeNumberInput(std::move(title), std::move(spec), std::move(onDone)));
}

} // namespace ui
