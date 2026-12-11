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
const char* const KEYS[WidgetCount] = {"mem", "fps", "clock", "net", "bt", "bat"}; // ключі prefs
const char* const NAMES[WidgetCount] = {"Memory", "FPS", "Clock", "Network", "Bluetooth", "Battery"};
const Align ALIGN[WidgetCount] = {Align::Left, Align::Left, Align::Center, Align::Right, Align::Right, Align::Right};
const Config DEFAULTS = {{Mode::Value, Mode::Off, Mode::Icon, Mode::Icon, Mode::Icon, Mode::Icon}, false};

const lv_color_t OFF = lv_color_hex(0x46505A);
const lv_color_t GOOD = lv_color_hex(0x40D060);
const lv_color_t WARN = lv_color_hex(0xFFC040);
const lv_color_t BAD = lv_color_hex(0xFF5050);
const lv_color_t BLUE = lv_color_hex(0x3C8CFF);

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
// PSRAM — окремий контейнер (на круглому кожен повертається по дузі сам, інакше довгий віджет іде по хорді),
// але режим — спільний з Memory. Прямокутний: «/» на початку контейнера PSRAM.
lv_obj_t* psramBox = nullptr;
Gauge psramGauge;
lv_obj_t* psramText = nullptr;
lv_obj_t* memSep = nullptr;
lv_obj_t* fpsText = nullptr;
lv_obj_t* clockText = nullptr;
lv_obj_t* bars[4] = {};
lv_obj_t* btIcon = nullptr;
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

// Круглий: віджети висять поверх вмісту (мапа, ігри) — напівпрозора чорна «пігулка» під кожним, щоб читались.
// Лише під віджетом: його рамка й так у covered(), тож pushFrame не передає більше через LVGL.
void backdrop(lv_obj_t* o) {
    if (!screen().round)
        return;
    lv_obj_set_style_bg_color(o, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_50, 0);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(o, 7, 0);
    lv_obj_set_style_pad_ver(o, 3, 0);
}

lv_obj_t* box(lv_obj_t* parent) {
    lv_obj_t* o = plain(parent);
    backdrop(o);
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

// Частина віджета пам'яті: смужка (заливка — зайнята частина) або число вільної; колір — за запасом (good/warn у КБ)
void updateMemoryPart(Mode m, Gauge& g, lv_obj_t* text, uint32_t free, uint32_t total, uint32_t goodKb, uint32_t warnKb) {
    setShown(lv_obj_get_parent(g.body), m == Mode::Icon && total > 0);
    setShown(text, m == Mode::Value && total > 0);
    if (total == 0)
        return;
    const uint32_t kb = free / 1024;
    const lv_color_t c = kb > goodKb ? GOOD : kb > warnKb ? WARN : BAD;
    if (m == Mode::Icon) {
        setGauge(g, total > free ? int((total - free) * 100ull / total) : 0, c);
    } else {
        char buf[16];
        if (kb >= 10 * 1024)
            snprintf(buf, sizeof(buf), "%uM", unsigned(kb / 1024));
        else if (kb >= 1024)
            snprintf(buf, sizeof(buf), "%u.%uM", unsigned(kb / 1024), unsigned(kb % 1024 * 10 / 1024));
        else
            snprintf(buf, sizeof(buf), "%uK", unsigned(kb));
        setLabel(text, buf);
        lv_obj_set_style_text_color(text, c, 0);
    }
}

// Внутрішня RAM / PSRAM
void updateMemory() {
    const Mode m = cfg.modes[Memory];
    const uint32_t ram = nilka::sys::totalHeap(), psram = nilka::sys::totalPsram();
    setShown(widgets[Memory], m != Mode::Off && ram > 0);
    setShown(psramBox, m != Mode::Off && psram > 0 && cfg.psram);
    if (m == Mode::Off || ram == 0)
        return;
    updateMemoryPart(m, memGauge, memText, nilka::sys::freeHeap(), ram, 64, 24);
    updateMemoryPart(m, psramGauge, psramText, nilka::sys::freePsram(), psram, 1024, 256);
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

// BT-колонка: синя — підключена, сіра — підключається, інакше схована
void updateBluetooth() {
    const nilka::btaudio::State st = nilka::btaudio::state();
    const bool on = nilka::btaudio::available() && st != nilka::btaudio::State::Idle;
    setShown(widgets[Bluetooth], cfg.modes[Bluetooth] != Mode::Off && on);
    if (on)
        lv_obj_set_style_text_color(btIcon, st == nilka::btaudio::State::Connecting ? OFF : BLUE, 0);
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
    for (int w = 0; w < WidgetCount; w++) {
        if (ALIGN[w] != a)
            continue;
        if (!lv_obj_has_flag(widgets[w], LV_OBJ_FLAG_HIDDEN))
            v.push_back(widgets[w]);
        if (w == Memory && !lv_obj_has_flag(psramBox, LV_OBJ_FLAG_HIDDEN))
            v.push_back(psramBox); // одразу за RAM
    }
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

// Прямокутний: RAM і «/ PSRAM» — щільно, як один віджет
int32_t gapAfter(const std::vector<lv_obj_t*>& g, size_t i) {
    return g[i] == widgets[Memory] && i + 1 < g.size() && g[i + 1] == psramBox ? 3 : GAP;
}

void placeRow(const std::vector<lv_obj_t*>& g, int32_t x) {
    for (size_t i = 0; i < g.size(); i++) {
        lv_obj_align(g[i], LV_ALIGN_LEFT_MID, x, 0);
        x += lv_obj_get_width(g[i]) + gapAfter(g, i);
    }
}

int32_t rowWidth(const std::vector<lv_obj_t*>& g) {
    int32_t w = 0;
    for (size_t i = 0; i < g.size(); i++)
        w += lv_obj_get_width(g[i]) + (i + 1 < g.size() ? gapAfter(g, i) : 0);
    return w;
}

// Відступ від бічного краю: панель зі скругленими кутами (радіус NILKA_DISPLAY_CORNER) обрізає верх смужки
int32_t sideInset() {
#ifdef NILKA_DISPLAY_CORNER
    const float r = NILKA_DISPLAY_CORNER, y = 4; // верх тексту
    const float d = r - y;
    const int32_t inset = int32_t(r - sqrtf(LV_MAX(0.0f, r * r - d * d)) + 0.5f) + 2;
    return LV_MAX(6, inset);
#else
    return 6;
#endif
}

void layoutRect() {
    const Screen& s = screen();
    const auto left = group(Align::Left), center = group(Align::Center), right = group(Align::Right);
    const int32_t inset = sideInset();
    placeRow(left, inset);
    placeRow(center, (s.w - rowWidth(center)) / 2);
    placeRow(right, s.w - inset - rowWidth(right));
}

void relayout() {
    if (!screen().round)
        lv_obj_set_width(root, screen().w); // поворот міняє ширину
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
    updateBluetooth();
    updateBattery(t == nullptr || ticks % BATTERY_EVERY == 0);
    ticks++;
    relayout();
}

void loadConfig() {
    for (int w = 0; w < WidgetCount; w++) {
        const int m = nilka::prefs::getInt(NS, KEYS[w], int(DEFAULTS.modes[w]));
        cfg.modes[w] = Mode(m < 0 ? 0 : LV_MIN(m, modeCount(Widget(w)) - 1)); // зник режим — найближчий
    }
    cfg.psram = nilka::prefs::getInt(NS, "psram", DEFAULTS.psram ? 1 : 0) != 0;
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
    psramBox = box(root);
    memSep = label(psramBox, lv_color_hex(0x8C96A0));
    lv_label_set_text(memSep, "/");
    setShown(memSep, !s.round);
    psramGauge = gauge(psramBox, 18, 9, false);
    psramText = label(psramBox, GOOD);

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

    widgets[Bluetooth] = box(root);
    btIcon = label(widgets[Bluetooth], BLUE);
    lv_label_set_text(btIcon, LV_SYMBOL_BLUETOOTH);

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

void resize() {
    if (root)
        relayout();
}

bool supported(Widget w) {
#if !NILKA_HAS_BTAUDIO
    if (w == Bluetooth)
        return false;
#endif
    return w < WidgetCount;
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
    add(psramBox);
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
    nilka::prefs::putInt(NS, "psram", c.psram ? 1 : 0);
    if (root)
        tick(nullptr);
}

int add(const std::string& text, Align align) {
    if (!root)
        return 0;
    Custom c{nextId++, align, label(root, lv_color_white())};
    backdrop(c.label);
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
