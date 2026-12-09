#include "dial.h"

void DialApp::setValue(int32_t v) {
    value = LV_CLAMP(0, v, 100);
    lv_arc_set_value(arc, value);
    lv_label_set_text_fmt(label, "%d", (int)value);
}

void DialApp::onCreate() {
    const ui::Screen& s = display();
    const int32_t side = LV_MIN(s.w, s.h) - 20;

    // Дуга — на весь екран (по краю круглого дисплея), не в безпечній зоні
    arc = lv_arc_create(screen());
    lv_group_remove_obj(arc); // значення крутимо самі через onEvent
    lv_obj_add_flag(arc, LV_OBJ_FLAG_ADV_HITTEST); // дотик лише по кільцю, не по всьому квадрату
    lv_obj_set_size(arc, side, side);
    lv_obj_center(arc);
    lv_arc_set_rotation(arc, 135);
    lv_arc_set_bg_angles(arc, 0, 270);
    lv_arc_set_range(arc, 0, 100);
    lv_obj_set_style_arc_width(arc, side / 18, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, side / 18, LV_PART_INDICATOR);
    lv_obj_add_event_cb(
        arc,
        [](lv_event_t* e) {
            auto* self = static_cast<DialApp*>(lv_event_get_user_data(e));
            self->setValue(lv_arc_get_value(self->arc));
        },
        LV_EVENT_VALUE_CHANGED,
        this
    );

    label = lv_label_create(content());
    lv_obj_set_style_text_font(label, &lv_font_montserrat_48, 0);
    lv_obj_center(label);

    lv_obj_t* hint = lv_label_create(content());
    lv_label_set_text(hint, s.has(nilka::CapKeys) ? "B = back" : "swipe down from top = back");
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_opa(hint, LV_OPA_60, 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, 0);

    setValue(value);
}

bool DialApp::onEvent(const nilka::Event& e) {
    if (e.action == nilka::Action::Next) {
        setValue(value + e.count());
        return true;
    }
    if (e.action == nilka::Action::Prev) {
        setValue(value - e.count());
        return true;
    }
    return false;
}
