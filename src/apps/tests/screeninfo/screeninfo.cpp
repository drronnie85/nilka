#include "screeninfo.h"

void ScreenInfoApp::onCreate() {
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
    lv_label_set_text_fmt(
        info,
        "%s\n%dx%d %s\nsafe %dx%d\n%s%s%s",
        NILKA_BOARD_NAME,
        (int)s.w,
        (int)s.h,
        s.round ? "round" : "rect",
        (int)s.safeW(),
        (int)s.safeH(),
        s.has(nilka::CapKeys) ? "keys " : "",
        s.has(nilka::CapEncoder) ? "encoder " : "",
        s.has(nilka::CapTouch) ? "touch" : ""
    );

    eventLabel = lv_label_create(c);
    lv_obj_set_style_text_font(eventLabel, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(eventLabel, lv_palette_main(LV_PALETTE_BLUE), 0);
    lv_label_set_text(eventLabel, "-");
}

bool ScreenInfoApp::onEvent(const nilka::Event& e) {
    if (e.type == nilka::EventType::TouchMove)
        return false;
    if (e.type == nilka::EventType::Gesture)
        lv_label_set_text_fmt(eventLabel, "%s -> %s", nilka::toString(e.gesture), nilka::toString(e.action));
    else
        lv_label_set_text_fmt(eventLabel, "%s -> %s", nilka::toString(e.type), nilka::toString(e.action));
    return false; // лише показуємо; Back і решта йдуть далі
}
