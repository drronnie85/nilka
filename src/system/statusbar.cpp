#include "statusbar.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <nilka.h>

#include "screen.h"
#include "ui.h"

namespace ui {
namespace statusbar {

namespace {

constexpr uint32_t TICK_MS = 1000;
constexpr uint32_t BATTERY_EVERY = 10; // тіків між вимірами батареї
constexpr int32_t GAP = 10; // між віджетами, px
const lv_color_t DIM = lv_color_hex(0x8090A0);
const lv_color_t OFF = lv_color_hex(0x46505A);

lv_obj_t* root = nullptr;
lv_obj_t* mem = nullptr;
lv_obj_t* clockLbl = nullptr;
lv_obj_t* wifi = nullptr; // контейнер з 4 смужками
lv_obj_t* bars[4] = {};
lv_obj_t* battery = nullptr;
uint32_t ticks = 0;
int batteryLevel = -1;
bool batteryExternal = false;
int connectingPhase = 0;

lv_obj_t* label(lv_color_t color) {
    lv_obj_t* l = lv_label_create(root);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

void setShown(lv_obj_t* o, bool on) {
    if (on == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
        lv_obj_set_flag(o, LV_OBJ_FLAG_HIDDEN, !on);
}

void setText(lv_obj_t* l, const char* t) {
    if (strcmp(lv_label_get_text(l), t) != 0)
        lv_label_set_text(l, t);
}

void updateWifi() {
    const nilka::wifi::State st = nilka::wifi::state();
    setShown(wifi, st != nilka::wifi::State::Off);
    int lit = 0;
    if (st == nilka::wifi::State::Connected)
        lit = nilka::wifi::bars(nilka::wifi::rssi()) + 1; // 1..4
    else if (st == nilka::wifi::State::Connecting)
        lit = connectingPhase = (connectingPhase % 4) + 1; // біжить — шукаємо
    for (int i = 0; i < 4; i++)
        lv_obj_set_style_bg_color(bars[i], i < lit ? lv_color_white() : OFF, 0);
}

void updateBattery() {
    if (ticks % BATTERY_EVERY == 0) {
        batteryLevel = nilka::battery::level();
        batteryExternal = nilka::battery::external();
    }
    setShown(battery, batteryLevel >= 0);
    if (batteryLevel < 0)
        return;
    const char* icon = batteryLevel >= 90   ? LV_SYMBOL_BATTERY_FULL
                       : batteryLevel >= 65 ? LV_SYMBOL_BATTERY_3
                       : batteryLevel >= 40 ? LV_SYMBOL_BATTERY_2
                       : batteryLevel >= 15 ? LV_SYMBOL_BATTERY_1
                                            : LV_SYMBOL_BATTERY_EMPTY;
    char buf[24];
    if (batteryExternal)
        snprintf(buf, sizeof(buf), LV_SYMBOL_CHARGE); // від USB — заряд невідомий
    else
        snprintf(buf, sizeof(buf), "%s %d%%", icon, batteryLevel);
    setText(battery, buf);
    lv_obj_set_style_text_color(battery, batteryLevel < 15 ? lv_color_hex(0xFF5050) : lv_color_white(), 0);
}

void updateTexts() {
    char buf[16];
    const uint32_t heap = nilka::sys::freeHeap();
    setShown(mem, heap > 0);
    snprintf(buf, sizeof(buf), "%uK", unsigned(heap / 1024));
    setText(mem, buf);

    struct tm t;
    const bool known = nilka::timesync::local(t);
    setShown(clockLbl, known);
    if (known) {
        snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
        setText(clockLbl, buf);
    }
}

// Круглий: віджети зліва направо вздовж дуги вгорі, по центру — вертикаль; кожен повернутий по дотичній
void layoutRound() {
    const Screen& s = screen();
    lv_obj_t* order[] = {mem, clockLbl, wifi, battery};
    const float cx = s.w / 2.0f, cy = s.h / 2.0f;
    const float r = LV_MIN(s.w, s.h) / 2.0f - 17; // центр рядка — трохи всередині краю
    float total = 0;
    for (lv_obj_t* o : order)
        if (!lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
            total += (lv_obj_get_width(o) + GAP) / r;
    float a = -total / 2;
    for (lv_obj_t* o : order) {
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
            continue;
        const int32_t w = lv_obj_get_width(o), h = lv_obj_get_height(o);
        const float span = (w + GAP) / r;
        const float mid = a + span / 2;
        a += span;
        const int32_t x = int32_t(cx + r * sinf(mid)) - w / 2;
        const int32_t y = int32_t(cy - r * cosf(mid)) - h / 2;
        lv_obj_set_pos(o, x, y);
        lv_obj_set_style_transform_pivot_x(o, w / 2, 0);
        lv_obj_set_style_transform_pivot_y(o, h / 2, 0);
        lv_obj_set_style_transform_rotation(o, int32_t(mid * 1800.0f / 3.14159265f), 0);
    }
}

// Прямокутний: годинник ліворуч, решта праворуч
void layoutRect() {
    const Screen& s = screen();
    lv_obj_align(clockLbl, LV_ALIGN_LEFT_MID, 6, 0);
    int32_t x = s.w - 6;
    lv_obj_t* right[] = {battery, wifi, mem};
    for (lv_obj_t* o : right) {
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
            continue;
        x -= lv_obj_get_width(o);
        lv_obj_align(o, LV_ALIGN_LEFT_MID, x, 0);
        x -= GAP;
    }
}

void tick(lv_timer_t*) {
    updateTexts();
    updateWifi();
    updateBattery();
    ticks++;
    lv_obj_update_layout(root);
    if (screen().round)
        layoutRound();
    else
        layoutRect();
}

} // namespace

void begin() {
    const Screen& s = screen();
    root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(root);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    if (s.round) {
        lv_obj_set_size(root, s.w, s.h); // прозорий — малюються лише віджети
    } else {
        lv_obj_set_size(root, s.w, HEIGHT);
        lv_obj_set_style_bg_color(root, lv_color_hex(0x0C1014), 0);
        lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    }

    mem = label(DIM);
    clockLbl = label(lv_color_white());
    battery = label(lv_color_white());

    wifi = lv_obj_create(root);
    lv_obj_remove_style_all(wifi);
    lv_obj_remove_flag(wifi, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(wifi, 14, 12);
    for (int i = 0; i < 4; i++) {
        bars[i] = lv_obj_create(wifi);
        lv_obj_remove_style_all(bars[i]);
        lv_obj_set_style_bg_opa(bars[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(bars[i], 1, 0);
        const int32_t h = 3 + i * 3;
        lv_obj_set_size(bars[i], 2, h);
        lv_obj_set_pos(bars[i], i * 4, 12 - h);
    }

    tick(nullptr);
    lv_timer_create(tick, TICK_MS, nullptr);
}

void setVisible(bool on) {
    if (root)
        setShown(root, on);
}

bool visible() {
    return root && !lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN);
}

} // namespace statusbar
} // namespace ui
