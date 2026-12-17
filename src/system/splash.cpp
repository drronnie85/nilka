#include "splash.h"

#include <lvgl.h>
#include <nilka.h>

#include "imagecodec.h"
#include "screen.h"

namespace ui {
namespace splash {

namespace {

lv_obj_t* scr = nullptr;
uint8_t* data = nullptr;
lv_image_dsc_t dsc;

void onDelete(lv_event_t*) {
    nilka::os::reallocLarge(data, 0);
    data = nullptr;
}

} // namespace

void show() {
    size_t n = 0;
    data = ui::image::readFile(PATH, n);
    if (!data)
        return;
    dsc = {};
    dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc.header.cf = LV_COLOR_FORMAT_RAW;
    dsc.data = data;
    dsc.data_size = uint32_t(n);
    scr = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, onDelete, LV_EVENT_DELETE, nullptr);
    lv_obj_t* gif = lv_gif_create(scr);
    lv_gif_set_src(gif, &dsc);
    const int32_t w = lv_image_get_src_width(gif), h = lv_image_get_src_height(gif);
    if (w <= 0 || h <= 0) {
        lv_obj_delete(scr);
        scr = nullptr;
        return;
    }
    // Вписати: на круглому — у вписаний квадрат, щоб кути картинки не обрізало колом
    const Screen& s = screen();
    const int32_t bw = s.round ? s.safeW() : s.w, bh = s.round ? s.safeH() : s.h;
    int32_t scale = w * bh > h * bw ? bw * 256 / w : bh * 256 / h;
    if (scale > 256)
        scale = 256; // більшою не робимо: 1:1 чіткіше й швидше
    lv_image_set_scale(gif, uint32_t(scale));
    lv_obj_center(gif);
    lv_screen_load(scr);
}

void hide() {
    if (!scr)
        return;
    lv_obj_delete_delayed(scr, 600); // лаунчер може ще виїжджати анімацією поверх
    scr = nullptr;
}

} // namespace splash
} // namespace ui
