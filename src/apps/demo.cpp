#include "demo.h"

#include "system/appmanager.h"

// Montserrat у LVGL — лише латиниця; кирилиця з'явиться разом з власними шрифтами.

namespace {

template <class T>
void openOnClick(lv_obj_t* btn) {
    lv_obj_add_event_cb(
        btn, [](lv_event_t*) { ui::AppManager::open(new T()); }, LV_EVENT_CLICKED, nullptr);
}

lv_obj_t* addButton(lv_obj_t* parent, const char* text) {
    lv_obj_t* btn = lv_button_create(parent);
    lv_obj_set_width(btn, lv_pct(100));
    lv_obj_t* l = lv_label_create(btn);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return btn;
}

} // namespace

// ---------------------------------------------------------------- Home

void HomeApp::onCreate() {
    lv_obj_t* c = content();
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(c, 12, 0);
    lv_obj_set_style_pad_hor(c, 16, 0);

    lv_obj_t* title = lv_label_create(c);
    lv_label_set_text(title, "nilka");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_48, 0);

    openOnClick<DialApp>(addButton(c, LV_SYMBOL_REFRESH "  Dial"));
    openOnClick<InfoApp>(addButton(c, LV_SYMBOL_SETTINGS "  Screen"));
}

// ---------------------------------------------------------------- Dial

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
        LV_EVENT_VALUE_CHANGED, this);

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

// ---------------------------------------------------------------- Info

void InfoApp::onCreate() {
    const ui::Screen& s = display();

    // Рамка безпечної зони — на весь екран, щоб її було видно
    lv_obj_t* frame = lv_obj_create(screen());
    lv_obj_remove_style_all(frame);
    lv_obj_set_pos(frame, s.safe.x1, s.safe.y1);
    lv_obj_set_size(frame, s.safeW(), s.safeH());
    lv_obj_set_style_border_width(frame, 1, 0);
    lv_obj_set_style_border_color(frame, lv_palette_main(LV_PALETTE_ORANGE), 0);
    lv_obj_set_style_border_opa(frame, LV_OPA_70, 0);

    lv_obj_t* c = content();
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(c, 6, 0);

    lv_obj_t* info = lv_label_create(c);
    lv_obj_set_style_text_font(info, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(info, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text_fmt(info, "%s\n%dx%d %s\nsafe %dx%d\n%s%s%s", NILKA_BOARD_NAME, (int)s.w, (int)s.h,
                          s.round ? "round" : "rect", (int)s.safeW(), (int)s.safeH(),
                          s.has(nilka::CapKeys) ? "keys " : "", s.has(nilka::CapEncoder) ? "encoder " : "",
                          s.has(nilka::CapTouch) ? "touch" : "");

    eventLabel = lv_label_create(c);
    lv_obj_set_style_text_font(eventLabel, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(eventLabel, lv_palette_main(LV_PALETTE_BLUE), 0);
    lv_label_set_text(eventLabel, "-");
}

bool InfoApp::onEvent(const nilka::Event& e) {
    if (e.type == nilka::EventType::TouchMove) return false;
    if (e.type == nilka::EventType::Gesture)
        lv_label_set_text_fmt(eventLabel, "%s -> %s", nilka::toString(e.gesture), nilka::toString(e.action));
    else
        lv_label_set_text_fmt(eventLabel, "%s -> %s", nilka::toString(e.type), nilka::toString(e.action));
    return false; // лише показуємо; Back і решта йдуть далі
}
