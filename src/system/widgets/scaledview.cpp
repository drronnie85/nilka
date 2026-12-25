#include "scaledview.h"
#include "system/simtext.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace ui {

namespace {

#if defined(__GNUC__) && !defined(__clang__)
#define NILKA_FAST __attribute__((optimize("O2"), noinline))
#else
#define NILKA_FAST
#endif

// Координата в маску (16.16, з рамкою) для кожного пікселя — лінійна: start + i * step
NILKA_FAST void scaleA8(const lv_draw_buf_t* src, lv_draw_buf_t* dst, int32_t u0, int32_t v0, int32_t step) {
    const int32_t w = int32_t(dst->header.w), h = int32_t(dst->header.h);
    for (int32_t y = 0; y < h; y++) {
        const int32_t v = v0 + y * step;
        const uint8_t* a = src->data + (v >> 16) * int32_t(src->header.stride);
        const uint8_t* b = a + src->header.stride;
        const uint32_t fy = uint32_t(v >> 8) & 255;
        uint8_t* out = dst->data + y * int32_t(dst->header.stride);
        int32_t u = u0;
        for (int32_t x = 0; x < w; x++, u += step) {
            const int32_t i = u >> 16;
            const uint32_t fx = uint32_t(u >> 8) & 255;
            const uint32_t t = a[i] * (256 - fx) + a[i + 1] * fx;
            const uint32_t l = b[i] * (256 - fx) + b[i + 1] * fx;
            out[x] = uint8_t((t * (256 - fy) + l * fy) >> 16);
        }
    }
}

// По два канали за раз
inline uint32_t mix(uint32_t a, uint32_t b, uint32_t f) {
    const uint32_t rb = ((a & 0xFF00FF) * (256 - f) + (b & 0xFF00FF) * f) >> 8;
    const uint32_t ag = ((a >> 8) & 0xFF00FF) * (256 - f) + ((b >> 8) & 0xFF00FF) * f;
    return (rb & 0xFF00FF) | (ag & 0xFF00FF00);
}

NILKA_FAST void scaleArgb(const lv_draw_buf_t* src, lv_draw_buf_t* dst, int32_t u0, int32_t v0, int32_t step) {
    const int32_t w = int32_t(dst->header.w), h = int32_t(dst->header.h);
    for (int32_t y = 0; y < h; y++) {
        const int32_t v = v0 + y * step;
        const auto* a = reinterpret_cast<const uint32_t*>(src->data + (v >> 16) * int32_t(src->header.stride));
        const auto* b = reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(a) + src->header.stride);
        const uint32_t fy = uint32_t(v >> 8) & 255;
        auto* out = reinterpret_cast<uint32_t*>(dst->data + y * int32_t(dst->header.stride));
        int32_t u = u0;
        for (int32_t x = 0; x < w; x++, u += step) {
            const int32_t i = u >> 16;
            const uint32_t fx = uint32_t(u >> 8) & 255;
            out[x] = mix(mix(a[i], a[i + 1], fx), mix(b[i], b[i + 1], fx), fy);
        }
    }
}

void destroy(lv_draw_buf_t*& b) {
    if (b)
        lv_draw_buf_destroy(b);
    b = nullptr;
}

} // namespace

ScaledView::~ScaledView() {
    if (view) // об'єкт видалить екран (або remove()) — малювати йому вже нічого
        lv_obj_remove_event_cb_with_user_data(view, nullptr, this);
#ifdef NILKA_SIM
        simText(view, nullptr);
#endif
    freeMasks();
}

void ScaledView::freeMasks() {
    for (Part& p : parts) {
        destroy(p.full);
        destroy(p.scaled);
    }
    parts.clear();
    dirty = true;
    curScale = -1;
}

void ScaledView::remove() {
    if (view)
        lv_obj_delete(view);
    view = nullptr;
}

void ScaledView::hide() {
    if (view && !lv_obj_has_flag(view, LV_OBJ_FLAG_HIDDEN))
        lv_obj_add_flag(view, LV_OBJ_FLAG_HIDDEN);
}

void ScaledView::recolored() {
    if (view)
        lv_obj_invalidate(view);
}

void ScaledView::addPart(lv_obj_t* source, lv_obj_t* o) {
    const int32_t w = lv_obj_get_width(o), h = lv_obj_get_height(o);
    if (w <= 0 || h <= 0)
        return;
    lv_draw_buf_t* shot = lv_snapshot_take(o, LV_COLOR_FORMAT_ARGB8888);
    if (!shot)
        return;
    const bool image = lv_obj_check_type(o, &lv_image_class);
    const int32_t sw = int32_t(shot->header.w), sh = int32_t(shot->header.h), ext = (sw - w) / 2;
    Part p;
    p.obj = o;
    p.image = image;
    lv_area_t a, s;
    lv_obj_get_coords(o, &a);
    lv_obj_get_coords(source, &s);
    p.x = a.x1 - s.x1 - ext;
    p.y = a.y1 - s.y1 - ext;
    p.full = lv_draw_buf_create(uint32_t(sw + 2), uint32_t(sh + 2), image ? LV_COLOR_FORMAT_ARGB8888 : LV_COLOR_FORMAT_A8, 0);
    if (p.full) {
        lv_draw_buf_clear(p.full, nullptr);
        for (int32_t y = 0; y < sh; y++) {
            const uint8_t* in = shot->data + y * int32_t(shot->header.stride);
            uint8_t* out = p.full->data + (y + 1) * int32_t(p.full->header.stride);
            if (image)
                memcpy(out + 4, in, size_t(sw) * 4);
            else
                for (int32_t x = 0; x < sw; x++)
                    out[x + 1] = in[x * 4 + 3];
        }
        parts.push_back(p);
    }
    lv_draw_buf_destroy(shot);
}

void ScaledView::capture(lv_obj_t* source) {
    freeMasks();
    lv_obj_update_layout(source);
    if (lv_obj_check_type(source, &lv_label_class)) {
        addPart(source, source);
    } else {
        const uint32_t n = lv_obj_get_child_count(source);
        for (uint32_t i = 0; i < n; i++) {
            lv_obj_t* o = lv_obj_get_child(source, int32_t(i));
            if (!lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
                addPart(source, o);
        }
    }
    dirty = false;
}

void ScaledView::rescale(lv_obj_t* source, int32_t scale) {
    curScale = scale;
    const int32_t w = lv_obj_get_width(source), h = lv_obj_get_height(source);
    const float s = float(scale) / 256.0f;
    const int32_t hw = int32_t(ceilf(float(w) * s / 2)) + 2, hh = int32_t(ceilf(float(h) * s / 2)) + 2;
    lv_obj_set_size(view, 2 * hw, 2 * hh);
    // Центр source у view: непарна ширина — на пів пікселя далі, як у справжнього об'єкта за LV_ALIGN_CENTER
    const float cx = float(hw) + (w & 1 ? 0.5f : 0.0f), cy = float(hh) + (h & 1 ? 0.5f : 0.0f);
    const int32_t step = int32_t(65536.0f / s);
    for (Part& p : parts) {
        const int32_t fw = int32_t(p.full->header.w), fh = int32_t(p.full->header.h);
        // Координата маски для центру пікселя X: (X + 0.5 - cx) / s + w/2 - p.x + 1 (рамка) - 0.5; межі — [0, fw - 1)
        const float ou = float(w) / 2 - float(p.x) + 0.5f, ov = float(h) / 2 - float(p.y) + 0.5f;
        const int32_t x1 = std::max<int32_t>(0, int32_t(ceilf((0.01f - ou) * s + cx - 0.5f)));
        const int32_t y1 = std::max<int32_t>(0, int32_t(ceilf((0.01f - ov) * s + cy - 0.5f)));
        const int32_t u0 = int32_t(((float(x1) + 0.5f - cx) / s + ou) * 65536.0f);
        const int32_t v0 = int32_t(((float(y1) + 0.5f - cy) / s + ov) * 65536.0f);
        const int32_t nx = (((fw - 1) << 16) - 1 - u0) / step + 1, ny = (((fh - 1) << 16) - 1 - v0) / step + 1;
        if (nx <= 0 || ny <= 0 || u0 < 0 || v0 < 0) {
            destroy(p.scaled);
            continue;
        }
        const lv_color_format_t cf = p.image ? LV_COLOR_FORMAT_ARGB8888 : LV_COLOR_FORMAT_A8;
        if (!p.scaled || !lv_draw_buf_reshape(p.scaled, cf, uint32_t(nx), uint32_t(ny), 0)) {
            destroy(p.scaled);
            p.scaled = lv_draw_buf_create(uint32_t(std::max(nx, fw)), uint32_t(std::max(ny, fh)), cf, 0);
            if (!p.scaled || !lv_draw_buf_reshape(p.scaled, cf, uint32_t(nx), uint32_t(ny), 0)) {
                destroy(p.scaled);
                continue;
            }
        }
        if (p.image)
            scaleArgb(p.full, p.scaled, u0, v0, step);
        else
            scaleA8(p.full, p.scaled, u0, v0, step);
        p.area = {x1, y1, x1 + nx - 1, y1 + ny - 1};
    }
}

void ScaledView::show(lv_obj_t* source, int32_t y, int32_t scale, lv_opa_t opa) {
    if (!view) {
        view = lv_obj_create(lv_obj_get_parent(source));
        lv_obj_remove_style_all(view);
        lv_obj_remove_flag(view, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(view, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_move_to_index(view, lv_obj_get_index(source)); // на місце source: над підкладкою, під дугами й заголовком
        lv_obj_add_event_cb(view, onDraw, LV_EVENT_DRAW_MAIN, this);
        lv_obj_add_event_cb(view, [](lv_event_t* e) {
            static_cast<ScaledView*>(lv_event_get_user_data(e))->view = nullptr;
        }, LV_EVENT_DELETE, this);
    }
    const bool again = dirty;
    if (again)
        capture(source);
#ifdef NILKA_SIM
    if (again) {
        text.clear();
        for (uint32_t i = 0; i < lv_obj_get_child_count(source); i++) {
            lv_obj_t* c = lv_obj_get_child(source, int32_t(i));
            if (lv_obj_check_type(c, &lv_label_class) && !lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN))
                text += (text.empty() ? "" : " ") + std::string(lv_label_get_text(c));
        }
    }
    simText(view, &text);
#endif
    if (again || scale != curScale) {
        rescale(source, scale);
        lv_obj_invalidate(view);
    }
    if (y != curY) {
        curY = y;
        lv_obj_align(view, LV_ALIGN_CENTER, 0, y);
    }
    if (opa != curOpa) {
        curOpa = opa;
        lv_obj_invalidate(view);
    }
    if (lv_obj_has_flag(view, LV_OBJ_FLAG_HIDDEN))
        lv_obj_remove_flag(view, LV_OBJ_FLAG_HIDDEN);
}

void ScaledView::onDraw(lv_event_t* e) {
    const auto* v = static_cast<const ScaledView*>(lv_event_get_user_data(e));
    lv_area_t c;
    lv_obj_get_coords(v->view, &c);
    for (const Part& p : v->parts) {
        if (!p.scaled)
            continue;
        lv_draw_image_dsc_t d;
        lv_draw_image_dsc_init(&d);
        d.src = p.scaled;
        d.opa = v->curOpa;
        if (!p.image)
            d.recolor = lv_obj_get_style_text_color(p.obj, LV_PART_MAIN);
        const lv_area_t a = {c.x1 + p.area.x1, c.y1 + p.area.y1, c.x1 + p.area.x2, c.y1 + p.area.y2};
        lv_draw_image(lv_event_get_layer(e), &d, &a);
    }
}

} // namespace ui
