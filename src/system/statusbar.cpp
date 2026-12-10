#include "statusbar.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include <nilka.h>

#include "screen.h"
#include "ui.h"

namespace ui {
namespace statusbar {

namespace {

constexpr uint32_t TICK_MS = 1000;
constexpr uint32_t BATTERY_EVERY = 1; // тіків між вимірами батареї (щосекунди — щоб швидко помітити USB)
constexpr int32_t GAP = 10; // між віджетами, px
constexpr float GROUP_GAP = 0.16f; // круглий: між групами, рад
constexpr const char* NS = "statusbar";
const char* const KEYS[WidgetCount] = {"mem", "fps", "clock", "net", "bat"}; // ключі prefs
const char* const NAMES[WidgetCount] = {"Memory", "FPS", "Clock", "Network", "Battery"};
const Align ALIGN[WidgetCount] = {Align::Left, Align::Left, Align::Center, Align::Right, Align::Right};
const Config DEFAULTS = {{Mode::Icon, Mode::Off, Mode::Icon, Mode::Icon, Mode::Icon}};

const lv_color_t OFF = lv_color_hex(0x46505A);
const lv_color_t GOOD = lv_color_hex(0x40D060);
const lv_color_t WARN = lv_color_hex(0xFFC040);
const lv_color_t BAD = lv_color_hex(0xFF5050);

// Індикатор-смужка: рамка + заливка (ширина за часткою); у батарейки — ще «носик» справа
struct Gauge {
    lv_obj_t* body = nullptr;
    lv_obj_t* fill = nullptr;
    lv_obj_t* nub = nullptr;
    int32_t inner = 0; // ширина заливки при 100%
};

Config cfg = DEFAULTS;
lv_obj_t* root = nullptr;
lv_obj_t* widgets[WidgetCount] = {}; // контейнер кожного системного віджета
Gauge memGauge;
lv_obj_t* memText = nullptr;
lv_obj_t* fpsText = nullptr;
lv_obj_t* clockText = nullptr;
lv_obj_t* bars[4] = {};
Gauge batGauge;
lv_obj_t* batCharge = nullptr; // блискавка поверх батарейки (живлення від USB)
lv_obj_t* batText = nullptr;

struct Custom {
    int id;
    Align align;
    lv_obj_t* label;
};
std::vector<Custom> customs;
int nextId = 1;

uint32_t ticks = 0;
int batteryLevel = -1;
bool batteryExternal = false;
int connectingPhase = 0;
uint32_t fpsAt = 0, fpsLvgl = 0, fpsPushed = 0; // попередній замір

lv_obj_t* plain(lv_obj_t* parent) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

lv_obj_t* box(lv_obj_t* parent) {
    lv_obj_t* o = plain(parent);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, 3, 0);
    return o;
}

lv_obj_t* label(lv_obj_t* parent, lv_color_t color) {
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

// Смужка w x h (рамка 1 px, зазор 1 px); nub — батарейка
Gauge gauge(lv_obj_t* parent, int32_t w, int32_t h, bool nub) {
    Gauge g;
    lv_obj_t* holder = plain(parent);
    lv_obj_set_size(holder, w + (nub ? 2 : 0), h);
    g.body = plain(holder);
    lv_obj_set_size(g.body, w, h);
    lv_obj_set_style_border_width(g.body, 1, 0);
    lv_obj_set_style_border_opa(g.body, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g.body, 2, 0);
    g.fill = plain(g.body);
    lv_obj_set_style_bg_opa(g.fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g.fill, 1, 0);
    g.inner = w - 4;
    lv_obj_set_size(g.fill, g.inner, h - 4);
    lv_obj_set_pos(g.fill, 1, 1); // від краю вмісту, тобто вже всередині рамки: рамка 1 + зазор 1
    if (nub) {
        g.nub = plain(holder);
        lv_obj_set_style_bg_opa(g.nub, LV_OPA_COVER, 0);
        lv_obj_set_size(g.nub, 2, h / 2);
        lv_obj_set_pos(g.nub, w, h / 4);
    }
    return g;
}

void setGauge(Gauge& g, int percent, lv_color_t c) {
    const int32_t w = LV_MAX(1, g.inner * LV_CLAMP(0, percent, 100) / 100);
    if (lv_obj_get_style_width(g.fill, 0) != w)
        lv_obj_set_width(g.fill, w);
    lv_obj_set_style_border_color(g.body, c, 0);
    lv_obj_set_style_bg_color(g.fill, c, 0);
    if (g.nub)
        lv_obj_set_style_bg_color(g.nub, c, 0);
}

void setShown(lv_obj_t* o, bool on) {
    if (on == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
        lv_obj_set_flag(o, LV_OBJ_FLAG_HIDDEN, !on);
}

void setLabel(lv_obj_t* l, const char* t) {
    if (strcmp(lv_label_get_text(l), t) != 0)
        lv_label_set_text(l, t);
}

void updateMemory() {
    const Mode m = cfg.modes[Memory];
    const uint32_t free = nilka::sys::freeHeap(), total = nilka::sys::totalHeap();
    setShown(widgets[Memory], m != Mode::Off && free > 0);
    if (m == Mode::Off || free == 0)
        return;
    // Колір — за запасом вільної внутрішньої RAM
    const uint32_t kb = free / 1024;
    const lv_color_t c = kb > 64 ? GOOD : kb > 24 ? WARN : BAD;
    setShown(lv_obj_get_parent(memGauge.body), m == Mode::Icon);
    setShown(memText, m == Mode::Value);
    if (m == Mode::Icon) {
        // Заливка — зайнята частина
        setGauge(memGauge, total > free ? int((total - free) * 100ull / total) : 0, c);
    } else {
        char buf[16];
        snprintf(buf, sizeof(buf), "%uK", unsigned(kb));
        setLabel(memText, buf);
        lv_obj_set_style_text_color(memText, c, 0);
    }
}

// Кадрів за секунду на екрані: LVGL або pushFrame (Lua) — що більше (під статусбаром полотно складає ще й LVGL)
void updateFps() {
    uint32_t l, p;
    frameCounters(l, p);
    const uint32_t now = nilka::os::millis();
    const uint32_t dt = now - fpsAt;
    const uint32_t n = LV_MAX(l - fpsLvgl, p - fpsPushed);
    fpsAt = now;
    fpsLvgl = l;
    fpsPushed = p;
    setShown(widgets[Fps], cfg.modes[Fps] != Mode::Off);
    if (dt == 0)
        return;
    char buf[12];
    snprintf(buf, sizeof(buf), "%uf", unsigned((n * 1000 + dt / 2) / dt));
    setLabel(fpsText, buf);
}

void updateClock() {
    struct tm t;
    const bool known = nilka::timesync::local(t);
    setShown(widgets[Clock], cfg.modes[Clock] != Mode::Off && known);
    if (known) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
        setLabel(clockText, buf);
    }
}

void updateNetwork() {
    const nilka::wifi::State st = nilka::wifi::state();
    setShown(widgets[Network], cfg.modes[Network] != Mode::Off && st != nilka::wifi::State::Off);
    int lit = 0;
    if (st == nilka::wifi::State::Connected)
        lit = nilka::wifi::bars(nilka::wifi::rssi()) + 1; // 1..4
    else if (st == nilka::wifi::State::Connecting)
        lit = connectingPhase = (connectingPhase % 4) + 1; // біжить — шукаємо
    for (int i = 0; i < 4; i++)
        lv_obj_set_style_bg_color(bars[i], i < lit ? lv_color_white() : OFF, 0);
}

void updateBattery(bool measure) {
    if (measure) {
        batteryLevel = nilka::battery::level();
        batteryExternal = nilka::battery::external();
    }
    const Mode m = cfg.modes[Battery];
    setShown(widgets[Battery], m != Mode::Off && batteryLevel >= 0);
    if (m == Mode::Off || batteryLevel < 0)
        return;
    // Від USB заряд невідомий — повна зелена батарейка з блискавкою
    const int l = batteryExternal ? 100 : batteryLevel;
    const lv_color_t c = l > 40 ? GOOD : l > 15 ? WARN : BAD;
    setShown(lv_obj_get_parent(batGauge.body), m == Mode::Icon);
    setShown(batText, m == Mode::Value);
    if (m == Mode::Icon) {
        setGauge(batGauge, l, c);
        setShown(batCharge, batteryExternal);
    } else {
        char buf[16];
        if (batteryExternal)
            snprintf(buf, sizeof(buf), LV_SYMBOL_CHARGE);
        else
            snprintf(buf, sizeof(buf), "%d%%", batteryLevel);
        setLabel(batText, buf);
        lv_obj_set_style_text_color(batText, c, 0);
    }
}

// Видимі віджети групи зліва направо: системні (у порядку Widget), потім застосунків
std::vector<lv_obj_t*> group(Align a) {
    std::vector<lv_obj_t*> v;
    for (int w = 0; w < WidgetCount; w++)
        if (ALIGN[w] == a && !lv_obj_has_flag(widgets[w], LV_OBJ_FLAG_HIDDEN))
            v.push_back(widgets[w]);
    for (const Custom& c : customs)
        if (c.align == a && !lv_obj_has_flag(c.label, LV_OBJ_FLAG_HIDDEN))
            v.push_back(c.label);
    return v;
}

// Круглий: група — дуга з кутовою шириною span; start — кут її лівого краю (рад, 0 — вгору, + — за годинниковою)
float span(const std::vector<lv_obj_t*>& g, float r) {
    float s = 0;
    for (lv_obj_t* o : g)
        s += (lv_obj_get_width(o) + GAP) / r;
    return s;
}

void placeArc(const std::vector<lv_obj_t*>& g, float start, float r) {
    const Screen& s = screen();
    const float cx = s.w / 2.0f, cy = s.h / 2.0f;
    float a = start;
    for (lv_obj_t* o : g) {
        const int32_t w = lv_obj_get_width(o), h = lv_obj_get_height(o);
        const float sp = (w + GAP) / r;
        const float mid = a + sp / 2;
        a += sp;
        const int32_t x = int32_t(cx + r * sinf(mid)) - w / 2;
        const int32_t y = int32_t(cy - r * cosf(mid)) - h / 2;
        lv_obj_set_pos(o, x, y);
        lv_obj_set_style_transform_pivot_x(o, w / 2, 0);
        lv_obj_set_style_transform_pivot_y(o, h / 2, 0);
        lv_obj_set_style_transform_rotation(o, int32_t(mid * 1800.0f / 3.14159265f), 0);
    }
}

void layoutRound() {
    const Screen& s = screen();
    const float r = LV_MIN(s.w, s.h) / 2.0f - 17; // центр рядка — трохи всередині краю
    const auto left = group(Align::Left), center = group(Align::Center), right = group(Align::Right);
    const float half = span(center, r) / 2;
    placeArc(center, -half, r);
    const float gap = center.empty() ? GROUP_GAP / 2 : GROUP_GAP;
    placeArc(left, -half - gap - span(left, r), r);
    placeArc(right, half + gap, r);
}

void placeRow(const std::vector<lv_obj_t*>& g, int32_t x) {
    for (lv_obj_t* o : g) {
        lv_obj_align(o, LV_ALIGN_LEFT_MID, x, 0);
        x += lv_obj_get_width(o) + GAP;
    }
}

int32_t rowWidth(const std::vector<lv_obj_t*>& g) {
    int32_t w = 0;
    for (lv_obj_t* o : g)
        w += lv_obj_get_width(o) + GAP;
    return g.empty() ? 0 : w - GAP;
}

void layoutRect() {
    const Screen& s = screen();
    const auto left = group(Align::Left), center = group(Align::Center), right = group(Align::Right);
    placeRow(left, 6);
    placeRow(center, (s.w - rowWidth(center)) / 2);
    placeRow(right, s.w - 6 - rowWidth(right));
}

void relayout() {
    lv_obj_update_layout(root);
    if (screen().round)
        layoutRound();
    else
        layoutRect();
}

void tick(lv_timer_t* t) {
    updateMemory();
    updateFps();
    updateClock();
    updateNetwork();
    updateBattery(t == nullptr || ticks % BATTERY_EVERY == 0);
    ticks++;
    relayout();
}

void loadConfig() {
    for (int w = 0; w < WidgetCount; w++) {
        const int m = nilka::prefs::getInt(NS, KEYS[w], int(DEFAULTS.modes[w]));
        cfg.modes[w] = Mode(m < 0 ? 0 : LV_MIN(m, modeCount(Widget(w)) - 1)); // зник режим — найближчий
    }
}

} // namespace

const char* widgetName(Widget w) {
    return w < WidgetCount ? NAMES[w] : "";
}

int modeCount(Widget w) {
    return w == Memory || w == Battery ? 3 : 2;
}

const char* modeName(Widget w, Mode m) {
    if (m == Mode::Off)
        return "off";
    if (modeCount(w) == 2)
        return "on";
    return m == Mode::Icon ? "icon" : "value";
}

void begin() {
    loadConfig();
    const Screen& s = screen();
    root = plain(lv_layer_top());
    if (s.round) {
        lv_obj_set_size(root, s.w, s.h); // прозорий — малюються лише віджети
    } else {
        lv_obj_set_size(root, s.w, HEIGHT);
        lv_obj_set_style_bg_color(root, lv_color_hex(0x0C1014), 0);
        lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    }

    widgets[Memory] = box(root);
    memGauge = gauge(widgets[Memory], 18, 9, false);
    memText = label(widgets[Memory], GOOD);

    widgets[Fps] = box(root);
    fpsText = label(widgets[Fps], lv_color_hex(0x60E060));

    widgets[Clock] = box(root);
    clockText = label(widgets[Clock], lv_color_white());

    widgets[Network] = box(root);
    lv_obj_t* w = plain(widgets[Network]);
    lv_obj_set_size(w, 14, 12);
    for (int i = 0; i < 4; i++) {
        bars[i] = plain(w);
        lv_obj_set_style_bg_opa(bars[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(bars[i], 1, 0);
        const int32_t h = 3 + i * 3;
        lv_obj_set_size(bars[i], 2, h);
        lv_obj_set_pos(bars[i], i * 4, 12 - h);
    }

    widgets[Battery] = box(root);
    batGauge = gauge(widgets[Battery], 20, 11, true);
    // Блискавка поверх заливки — темна, по центру корпусу
    batCharge = label(batGauge.body, lv_color_hex(0x101418));
    lv_obj_set_style_text_font(batCharge, &lv_font_montserrat_14, 0);
    lv_label_set_text(batCharge, LV_SYMBOL_CHARGE);
    lv_obj_set_style_transform_scale(batCharge, 160, 0);
    lv_obj_set_style_transform_pivot_x(batCharge, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(batCharge, lv_pct(50), 0);
    lv_obj_align(batCharge, LV_ALIGN_CENTER, 0, 0);
    batText = label(widgets[Battery], GOOD);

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

void covered(std::vector<lv_area_t>& out) {
    out.clear();
    if (!visible())
        return;
    const Screen& sc = screen();
    if (!sc.round) {
        out.push_back({0, 0, sc.w - 1, HEIGHT - 1}); // смужка з фоном
        return;
    }
    // Круглий: лише самі віджети (з поворотом), із запасом 2 px; межі по x — парні/непарні, як у pushFrame
    auto add = [&](lv_obj_t* o) {
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN))
            return;
        lv_area_t a;
        lv_obj_get_coords(o, &a); // transformed_area перетворює передану область — спершу рамка об'єкта
        lv_obj_get_transformed_area(o, &a, LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
        a.x1 = (a.x1 - 2) & ~1;
        a.x2 = (a.x2 + 2) | 1;
        a.y1 -= 2;
        a.y2 += 2;
        out.push_back(a);
    };
    for (lv_obj_t* w : widgets)
        add(w);
    for (const Custom& c : customs)
        add(c.label);
}

Config config() {
    Lock l;
    return cfg;
}

void setConfig(const Config& c) {
    Lock l;
    cfg = c;
    for (int w = 0; w < WidgetCount; w++)
        nilka::prefs::putInt(NS, KEYS[w], int(c.modes[w]));
    if (root)
        tick(nullptr);
}

int add(const std::string& text, Align align) {
    if (!root)
        return 0;
    Custom c{nextId++, align, label(root, lv_color_white())};
    lv_label_set_text(c.label, text.c_str());
    customs.push_back(c);
    relayout();
    return c.id;
}

void setText(int id, const std::string& text) {
    for (Custom& c : customs) {
        if (c.id == id) {
            setLabel(c.label, text.c_str());
            relayout();
            return;
        }
    }
}

void remove(int id) {
    for (auto it = customs.begin(); it != customs.end(); ++it) {
        if (it->id == id) {
            lv_obj_delete(it->label);
            customs.erase(it);
            relayout();
            return;
        }
    }
}

} // namespace statusbar
} // namespace ui
