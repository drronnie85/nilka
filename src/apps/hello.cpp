#include "hello.h"

#include <lvgl.h>
#include <nilka.h>

#include "system/ui.h"

namespace {

lv_obj_t* arc = nullptr;
lv_obj_t* valueLabel = nullptr;
lv_obj_t* touchLabel = nullptr;
lv_obj_t* eventLabel = nullptr;
int32_t value = 50;

void setValue(int32_t v) {
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    value = v;
    lv_arc_set_value(arc, value);
    lv_label_set_text_fmt(valueLabel, "%d", (int)value);
}

void onInput(const nilka::Event& e) {
    using nilka::Action;
    using nilka::EventType;
    if (e.action == Action::Next) setValue(value + e.count());
    else if (e.action == Action::Prev) setValue(value - e.count());

    // Показуємо все, крім шуму від руху пальця
    if (e.type == EventType::TouchMove) return;
    if (e.type == EventType::Gesture)
        lv_label_set_text_fmt(eventLabel, "%s -> %s", nilka::toString(e.gesture), nilka::toString(e.action));
    else if (e.action != Action::None)
        lv_label_set_text_fmt(eventLabel, "%s -> %s", nilka::toString(e.type), nilka::toString(e.action));
    else
        lv_label_set_text(eventLabel, nilka::toString(e.type));
    nilka::os::log("[input] %s %s\n", nilka::toString(e.type), nilka::toString(e.action));
}

void arcChangedCb(lv_event_t*) { setValue(lv_arc_get_value(arc)); }

void screenPressedCb(lv_event_t* e) {
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_label_set_text_fmt(touchLabel, "touch %d,%d", (int)p.x, (int)p.y);
}

} // namespace

void helloCreate() {
    lv_obj_t* scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, screenPressedCb, LV_EVENT_PRESSING, nullptr);

    arc = lv_arc_create(scr);
    const int32_t side = LV_MIN(nilka::display.width(), nilka::display.height()) - 20;
    lv_obj_set_size(arc, side, side);
    lv_obj_center(arc);
    lv_arc_set_rotation(arc, 135);
    lv_arc_set_bg_angles(arc, 0, 270);
    lv_arc_set_range(arc, 0, 100);
    lv_obj_set_style_arc_width(arc, side / 18, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, side / 18, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x202830), LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x2E9BFF), LV_PART_INDICATOR);
    lv_obj_add_event_cb(arc, arcChangedCb, LV_EVENT_VALUE_CHANGED, nullptr);

    lv_obj_t* title = lv_label_create(scr);
    lv_label_set_text(title, "nilka");
    lv_obj_set_style_text_color(title, lv_color_hex(0x8899AA), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -side / 5);

    valueLabel = lv_label_create(scr);
    lv_obj_set_style_text_font(valueLabel, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(valueLabel, lv_color_white(), 0);
    lv_obj_center(valueLabel);

    touchLabel = lv_label_create(scr);
    lv_obj_set_style_text_font(touchLabel, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(touchLabel, lv_color_hex(0x667788), 0);
    lv_label_set_text(touchLabel, "touch -,-");
    lv_obj_align(touchLabel, LV_ALIGN_CENTER, 0, side / 6);

    eventLabel = lv_label_create(scr);
    lv_obj_set_style_text_font(eventLabel, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(eventLabel, lv_color_hex(0x2E9BFF), 0);
    lv_label_set_text(eventLabel, "-");
    lv_obj_align(eventLabel, LV_ALIGN_CENTER, 0, side / 6 + 22);

    setValue(value);
    ui::setEventHandler(onInput);
}
