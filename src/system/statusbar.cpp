#include "statusbar.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include <nilka.h>

#include "screen.h"
#include "ui.h"
#include "users.h"

namespace ui {
namespace statusbar {

namespace {

constexpr uint32_t TICK_MS = 1000;
constexpr uint32_t BATTERY_EVERY = 1; // тіків між вимірами батареї (щосекунди — щоб швидко помітити USB)
constexpr int32_t GAP = 4; // між віджетами, px
constexpr float GROUP_GAP = 0.07f; // круглий: між групами, рад
constexpr const char* NS = "statusbar";
const char* const KEYS[WidgetCount] = {"mem", "fps", "clock", "ext", "net", "bt", "bat"}; // ключі prefs
const char* const NAMES[WidgetCount] = {"Memory", "FPS", "Clock", "Extension", "Network", "Bluetooth", "Battery"};
const Align ALIGN[WidgetCount] = {Align::Left,  Align::Left,  Align::Center, Align::Right,
                                  Align::Right, Align::Right, Align::Right};
const Config DEFAULTS = {{Mode::Value, Mode::Off, Mode::Icon, Mode::Icon, Mode::Icon, Mode::Icon, Mode::Icon}, false};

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
// Круглий: самі віджети — на невидимому екрані srcScr (без повороту); на root — готові повернуті картинки.
// Повернуті живі віджети LVGL перемальовував щоразу (~30-60 мс на кадр під статусбаром), картинка — дешева.
lv_obj_t* srcScr = nullptr;
struct Shown {
    lv_obj_t* src;
    lv_obj_t* img;
    lv_draw_buf_t* buf;
    int32_t angle; // 0.1°
};
std::vector<Shown> shown;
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
lv_obj_t* extIcon = nullptr;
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
// version(): ++ лише коли вигляд справді змінився (текст, видимість, колір, смужка) — знімок для pushFrame дорогий
// (повернуті віджети, ~60 мс на Knob), а tick оновлює все щосекунди
uint32_t ver = 0;
std::vector<lv_obj_t*> dirty; // віджети (діти srcScr), чий вигляд змінився — перезняти лише їх

// Вигляд o змінився: pushFrame перебудує накладку, а круглий — перезніме картинку лише віджета з o
void changed(lv_obj_t* o) {
    ver++;
    if (!srcScr) // прямокутний: картинок немає
        return;
    while (o) {
        lv_obj_t* parent = lv_obj_get_parent(o);
        if (parent == srcScr) {
            for (lv_obj_t* x : dirty)
                if (x == o)
                    return; // прихований віджет оновлюється щосекунди — без повторів
            dirty.push_back(o);
            return;
        }
        o = parent;
    }
}

bool takeDirty(lv_obj_t* o) {
    for (size_t i = 0; i < dirty.size(); i++)
        if (dirty[i] == o) {
            dirty.erase(dirty.begin() + long(i));
            return true;
        }
    return false;
}

void setTextColor(lv_obj_t* o, lv_color_t c) {
    if (!lv_color_eq(lv_obj_get_style_text_color(o, 0), c)) {
        lv_obj_set_style_text_color(o, c, 0);
        changed(o);
    }
}

void setBgColor(lv_obj_t* o, lv_color_t c) {
    if (!lv_color_eq(lv_obj_get_style_bg_color(o, 0), c)) {
        lv_obj_set_style_bg_color(o, c, 0);
        changed(o);
    }
}

lv_obj_t* host() {
    return srcScr ? srcScr : root;
}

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
    lv_obj_set_style_pad_hor(o, 5, 0);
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
    if (lv_obj_get_style_width(g.fill, 0) != w) {
        lv_obj_set_width(g.fill, w);
        changed(g.fill);
    }
    if (!lv_color_eq(lv_obj_get_style_border_color(g.body, 0), c)) {
        lv_obj_set_style_border_color(g.body, c, 0);
        changed(g.body);
    }
    setBgColor(g.fill, c);
    if (g.nub)
        setBgColor(g.nub, c);
}

void setShown(lv_obj_t* o, bool on) {
    if (on == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(o, LV_OBJ_FLAG_HIDDEN, !on);
        changed(o);
    }
}

void setLabel(lv_obj_t* l, const char* t) {
    if (strcmp(lv_label_get_text(l), t) != 0) {
        lv_label_set_text(l, t);
        changed(l);
    }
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
        setTextColor(text, c);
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
        setBgColor(bars[i], i < lit ? lv_color_white() : OFF);
}

// BT-колонка: синя — підключена, сіра — підключається, інакше схована
void updateBluetooth() {
    const nilka::btaudio::State st = nilka::btaudio::state();
    const bool on = nilka::btaudio::available() && st != nilka::btaudio::State::Idle;
    setShown(widgets[Bluetooth], cfg.modes[Bluetooth] != Mode::Off && on);
    if (on)
        setTextColor(btIcon, st == nilka::btaudio::State::Connecting ? OFF : BLUE);
}

// Модуль розширення: зелений — на зв'язку, сірий — шукаємо, синій — сполучення; вимкнено / не сполучено — сховано
void updateExtension() {
#if NILKA_STATUSBAR_EXT
    const nilka::ext::State st = nilka::ext::state();
    const bool on = nilka::ext::source() == nilka::ext::Source::Module && st != nilka::ext::State::Off;
    setShown(widgets[Extension], cfg.modes[Extension] != Mode::Off && on);
    if (on)
        setTextColor(extIcon, st == nilka::ext::State::Connected ? GOOD
                              : st == nilka::ext::State::Pairing ? BLUE
                                                                  : OFF);
#else
    setShown(widgets[Extension], false);
#endif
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
        setTextColor(batText, c);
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

// Повернути ARGB8888 на angle (0.1°, за годинниковою) білінійно; прозоре — поза джерелом
lv_draw_buf_t* rotated(const lv_draw_buf_t* s, int32_t angle) {
    const float a = angle * 3.14159265f / 1800.0f, c = cosf(a), sn = sinf(a);
    const int32_t w = s->header.w, h = s->header.h;
    const int32_t W = int32_t(ceilf(fabsf(w * c) + fabsf(h * sn))) + 2, H = int32_t(ceilf(fabsf(w * sn) + fabsf(h * c))) + 2;
    lv_draw_buf_t* d = lv_draw_buf_create(W, H, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
    if (!d)
        return nullptr;
    auto px = [&](int32_t x, int32_t y) -> lv_color32_t {
        if (uint32_t(x) >= uint32_t(w) || uint32_t(y) >= uint32_t(h))
            return lv_color32_t{0, 0, 0, 0};
        return reinterpret_cast<const lv_color32_t*>(s->data + size_t(y) * s->header.stride)[x];
    };
    // Афінне відображення в 16.16: уздовж рядка джерело зсувається на (c, -sn) за піксель
    const int32_t C = int32_t(lroundf(c * 65536)), SN = int32_t(lroundf(sn * 65536));
    const float scx = w / 2.0f, scy = h / 2.0f, dcx = W / 2.0f, dcy = H / 2.0f;
    for (int32_t y = 0; y < H; y++) {
        auto* row = reinterpret_cast<lv_color32_t*>(d->data + size_t(y) * d->header.stride);
        const float dx = 0.5f - dcx, dy = y + 0.5f - dcy;
        // +32768 зсуву: floor для від'ємних через зміщення на 1 піксель (x+1, потім -1)
        int32_t sx = int32_t(lroundf((dx * c + dy * sn + scx - 0.5f + 1) * 65536));
        int32_t sy = int32_t(lroundf((-dx * sn + dy * c + scy - 0.5f + 1) * 65536));
        for (int32_t x = 0; x < W; x++, sx += C, sy -= SN) {
            const int32_t x0 = (sx >> 16) - 1, y0 = (sy >> 16) - 1;
            const uint32_t fx = (uint32_t(sx) >> 8) & 0xFF, fy = (uint32_t(sy) >> 8) & 0xFF;
            const lv_color32_t p[4] = {px(x0, y0), px(x0 + 1, y0), px(x0, y0 + 1), px(x0 + 1, y0 + 1)};
            const uint32_t k[4] = {(256 - fx) * (256 - fy), fx * (256 - fy), (256 - fx) * fy, fx * fy}; // сума 65536
            uint32_t A = 0, R = 0, G = 0, B = 0; // альфа-зважено (інакше прозорі краї темнять)
            for (int i = 0; i < 4; i++) {
                const uint32_t wa = (k[i] >> 8) * p[i].alpha; // до 256*255
                A += wa;
                R += wa * p[i].red;
                G += wa * p[i].green;
                B += wa * p[i].blue;
            }
            if (A < 128) { // альфа < 0.5
                row[x] = lv_color32_t{0, 0, 0, 0};
                continue;
            }
            row[x] = lv_color32_t{uint8_t((B + A / 2) / A), uint8_t((G + A / 2) / A), uint8_t((R + A / 2) / A), uint8_t((A + 128) >> 8)};
        }
    }
    return d;
}

// Показати віджет src картинкою з центром (cx, cy), повернутою на angle; перезняти, якщо вигляд змінився
void show(lv_obj_t* src, float cx, float cy, int32_t angle) {
    Shown* e = nullptr;
    for (Shown& x : shown)
        if (x.src == src)
            e = &x;
    if (!e) {
        lv_obj_t* img = lv_image_create(root);
        lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
        shown.push_back({src, img, nullptr, INT32_MIN});
        e = &shown.back();
    }
    // Сусід змінив ширину — віджет лише зсунувся по дузі: до 1.5° повороту картинку не перезнімаємо, тільки переносимо
    if (takeDirty(src) || abs(e->angle - angle) > 15 || !e->buf) {
        e->angle = angle;
        lv_draw_buf_t* snap = lv_snapshot_take(src, LV_COLOR_FORMAT_ARGB8888);
        lv_draw_buf_t* b = snap ? rotated(snap, angle) : nullptr;
        if (snap)
            lv_draw_buf_destroy(snap);
        if (b) {
            lv_image_set_src(e->img, b); // спершу нове джерело, потім звільнити старе
            if (e->buf) {
                lv_image_cache_drop(e->buf);
                lv_draw_buf_destroy(e->buf);
            }
            e->buf = b;
        }
    }
    if (e->buf) {
        lv_obj_set_pos(e->img, int32_t(lroundf(cx - e->buf->header.w / 2.0f)), int32_t(lroundf(cy - e->buf->header.h / 2.0f)));
        lv_obj_remove_flag(e->img, LV_OBJ_FLAG_HIDDEN);
    }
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
        show(o, cx + r * sinf(mid), cy - r * cosf(mid), int32_t(lroundf(mid * 1800.0f / 3.14159265f)));
    }
}

void layoutRound() {
    const Screen& s = screen();
    const float r = LV_MIN(s.w, s.h) / 2.0f - 17; // центр рядка — трохи всередині краю
    const auto left = group(Align::Left), center = group(Align::Center), right = group(Align::Right);
    for (Shown& e : shown)
        if (lv_obj_has_flag(e.src, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(e.img, LV_OBJ_FLAG_HIDDEN);
    const float half = span(center, r) / 2;
    placeArc(center, -half, r);
    const float gap = center.empty() ? GROUP_GAP / 2 : GROUP_GAP;
    placeArc(left, -half - gap - span(left, r), r);
    placeArc(right, half + gap, r);
    // Корінь — лише до нижнього краю віджетів: знімок для pushFrame (snapshot) пропорційний площі кореня
    int32_t bottom = 0;
    for (const Shown& e : shown)
        if (!lv_obj_has_flag(e.img, LV_OBJ_FLAG_HIDDEN) && e.buf)
            bottom = LV_MAX(bottom, lv_obj_get_y(e.img) + int32_t(e.buf->header.h));
    const int32_t h = LV_MIN(s.h, bottom + 4);
    if (lv_obj_get_height(root) != h)
        lv_obj_set_height(root, h);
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
    lv_obj_update_layout(host());
    if (screen().round) {
        if (lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN))
            return; // повноекранний застосунок: картинки перезнімемо, коли статусбар покажуть (setVisible)
        // Lua-кадри йдуть з накладкою — нові картинки покаже наступний кадр; LVGL не перемальовує під ними полотно
        lv_display_t* d = lv_display_get_default();
        const bool quiet = ui::overlayStreaming();
        if (quiet)
            lv_display_enable_invalidation(d, false);
        layoutRound();
        if (quiet) {
            lv_obj_update_layout(root); // позиції / висоту LVGL застосовує в циклі рендеру — інакше інвалідує вже там
            lv_display_enable_invalidation(d, true);
        }
    } else {
        layoutRect();
    }
}

void tick(lv_timer_t* t) {
    updateMemory();
    updateFps();
    updateClock();
    updateExtension();
    updateNetwork();
    updateBluetooth();
    updateBattery(t == nullptr || ticks % BATTERY_EVERY == 0);
    ticks++;
    relayout();
}

void loadConfig() {
    for (int w = 0; w < WidgetCount; w++) {
        const int m = users::prefInt(NS, KEYS[w], int(DEFAULTS.modes[w]));
        cfg.modes[w] = Mode(m < 0 ? 0 : LV_MIN(m, modeCount(Widget(w)) - 1)); // зник режим — найближчий
    }
    cfg.psram = users::prefInt(NS, "psram", DEFAULTS.psram ? 1 : 0) != 0;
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
        lv_obj_set_size(root, s.w, s.h); // прозорий — малюються лише картинки віджетів
        srcScr = lv_obj_create(nullptr); // ніколи не показується — лише джерело знімків
    } else {
        lv_obj_set_size(root, s.w, HEIGHT);
        lv_obj_set_style_bg_color(root, lv_color_hex(0x0C1014), 0);
        lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    }

    widgets[Memory] = box(host());
    memGauge = gauge(widgets[Memory], 18, 9, false);
    memText = label(widgets[Memory], GOOD);
    psramBox = box(host());
    memSep = label(psramBox, lv_color_hex(0x8C96A0));
    lv_label_set_text(memSep, "/");
    setShown(memSep, !s.round);
    psramGauge = gauge(psramBox, 18, 9, false);
    psramText = label(psramBox, GOOD);

    widgets[Fps] = box(host());
    fpsText = label(widgets[Fps], lv_color_hex(0x60E060));

    widgets[Clock] = box(host());
    clockText = label(widgets[Clock], lv_color_white());

    widgets[Extension] = box(host());
    extIcon = label(widgets[Extension], OFF);
    lv_label_set_text(extIcon, LV_SYMBOL_USB);

    widgets[Network] = box(host());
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

    widgets[Bluetooth] = box(host());
    btIcon = label(widgets[Bluetooth], BLUE);
    lv_label_set_text(btIcon, LV_SYMBOL_BLUETOOTH);

    widgets[Battery] = box(host());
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
    ver++;
}

bool supported(Widget w) {
#if !NILKA_HAS_BTAUDIO
    if (w == Bluetooth)
        return false;
#endif
#if !NILKA_STATUSBAR_EXT
    if (w == Extension)
        return false;
#endif
    return w < WidgetCount;
}

void setVisible(bool on) {
    if (root) {
        setShown(root, on);
        if (on)
            relayout(); // поки був схований, картинки не оновлювались
    }
    ver++;
}

uint32_t version() {
    return ver;
}

void pieces(std::vector<Piece>& out) {
    out.clear();
    if (!visible())
        return;
    for (const Shown& e : shown)
        if (e.buf && !lv_obj_has_flag(e.img, LV_OBJ_FLAG_HIDDEN))
            out.push_back({e.buf, lv_obj_get_x(e.img), lv_obj_get_y(e.img)});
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
    // Круглий: картинки віджетів, із запасом 2 px; межі по x — парні/непарні, як у pushFrame
    for (const Shown& e : shown) {
        if (lv_obj_has_flag(e.img, LV_OBJ_FLAG_HIDDEN))
            continue;
        lv_area_t a;
        lv_obj_get_coords(e.img, &a);
        a.x1 = (a.x1 - 2) & ~1;
        a.x2 = (a.x2 + 2) | 1;
        a.y1 -= 2;
        a.y2 += 2;
        out.push_back(a);
    }
}

Config config() {
    Lock l;
    return cfg;
}

void reloadConfig() {
    loadConfig();
    if (root)
        tick(nullptr);
}

void setConfig(const Config& c) {
    Lock l;
    cfg = c;
    for (int w = 0; w < WidgetCount; w++)
        users::putPrefInt(NS, KEYS[w], int(c.modes[w]));
    users::putPrefInt(NS, "psram", c.psram ? 1 : 0);
    if (root)
        tick(nullptr);
}

int add(const std::string& text, Align align) {
    if (!root)
        return 0;
    Custom c{nextId++, align, label(host(), lv_color_white())};
    backdrop(c.label);
    lv_label_set_text(c.label, text.c_str());
    customs.push_back(c);
    ver++;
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
            for (auto sh = shown.begin(); sh != shown.end(); ++sh)
                if (sh->src == it->label) {
                    lv_obj_delete(sh->img);
                    if (sh->buf) {
                        lv_image_cache_drop(sh->buf);
                        lv_draw_buf_destroy(sh->buf);
                    }
                    shown.erase(sh);
                    break;
                }
            takeDirty(it->label);
            lv_obj_delete(it->label);
            customs.erase(it);
            ver++;
            relayout();
            return;
        }
    }
}

} // namespace statusbar
} // namespace ui
