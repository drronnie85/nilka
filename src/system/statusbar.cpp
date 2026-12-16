#include "statusbar.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <vector>

#include <nilka.h>

#include "screen.h"
#include "shell/shell.h"
#include "system/lua/manifest.h"
#include "system/lua/runtime.h"
#include "system/pkg/pkg.h"
#include "system/theme.h"
#include "ui.h"
#include "users.h"

namespace ui {
namespace statusbar {

namespace {

constexpr int32_t GAP = 4; // між віджетами, px
constexpr float GROUP_GAP = 0.07f; // круглий: між групами, рад
constexpr float LIMIT = 1.40f; // круглий: бічна група — не далі за ~80° від верху
constexpr const char* NS = "statusbar";
constexpr const char* ROM_DIR = "/rom/share/statusbar";
constexpr const char* DEF_LEFT = "memory";
constexpr const char* DEF_CENTER = "clock";
constexpr const char* DEF_RIGHT = "extension,wifi,bluetooth,battery";
constexpr uint32_t INIT_LIMIT_MS = 3000; // основний код віджета (читання файлів)
// Кадр: довше — віджет зупиняється (хук Lua перевіряє раз на 100 мс). З запасом: render() чекає ui::Lock, а LVGL
// тримає його на весь рендер (на старті — сотні мс); перший кадр — з лімітом ініціалізації.
constexpr uint32_t FRAME_LIMIT_MS = 3000; // чекання ui::Lock (LVGL тримає його весь рендер) теж рахується
constexpr uint32_t RETRY_MS = 30000; // зупинений (помилка / ліміт) — ще раз через стільки
constexpr int APP_ORDER = 100000; // віджети застосунків — після всіх у групі

lv_obj_t* root = nullptr;
// Круглий: пігулки — на невидимому екрані srcScr (рівні); на root — готові зігнуті картинки.
// Живі повернуті об'єкти LVGL перемальовував щоразу (~30-60 мс на кадр під статусбаром), картинка — дешева.
lv_obj_t* srcScr = nullptr;
struct Shown {
    lv_obj_t* src;
    lv_obj_t* img;
    lv_draw_buf_t* buf;
    int32_t angle; // 0.1°, на якому зігнуто
    int32_t ox, oy; // де в картинці точка дуги посередині пігулки
};
std::vector<Shown> shown;

struct WidgetView {
    std::string id;
    Align align = Align::Right;
    int order = APP_ORDER;
    lv_obj_t* box = nullptr; // пігулка
    lv_obj_t* image = nullptr; // кадр Lua-віджета
    lv_obj_t* text = nullptr; // мітка віджета застосунку
    lv_draw_buf_t* content = nullptr; // обрізаний кадр (джерело image)
    bool visible() const {
        return content || (text && lv_label_get_text(text)[0]);
    }
};
std::vector<std::unique_ptr<WidgetView>> views;
lv_obj_t* ellipsis[2] = {}; // «...» — ліва, права групи (не влізли)
int nextApp = 1;

// version(): ++ лише коли вигляд справді змінився — знімок для pushFrame дорогий
uint32_t ver = 0;
std::vector<lv_obj_t*> dirty; // пігулки (діти srcScr), чий вигляд змінився — перезняти лише їх

// Вигляд o змінився: pushFrame перебудує накладку, а круглий — перезніме картинку лише пігулки з o
void changed(lv_obj_t* o) {
    ver++;
    if (!srcScr) // прямокутний: картинок немає
        return;
    while (o) {
        lv_obj_t* parent = lv_obj_get_parent(o);
        if (parent == srcScr) {
            for (lv_obj_t* x : dirty)
                if (x == o)
                    return;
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
    return o;
}

lv_obj_t* label(lv_obj_t* parent, lv_color_t color) {
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, ui::theme::font(14), 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

void setShown(lv_obj_t* o, bool on) {
    if (on == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_flag(o, LV_OBJ_FLAG_HIDDEN, !on);
        changed(o);
    }
}

void dropBuf(lv_draw_buf_t* b) {
    if (b) {
        lv_image_cache_drop(b);
        lv_draw_buf_destroy(b);
    }
}

void forget(lv_obj_t* src) { // пігулку видаляють — її картинку теж
    for (auto sh = shown.begin(); sh != shown.end(); ++sh)
        if (sh->src == src) {
            lv_obj_delete(sh->img);
            dropBuf(sh->buf);
            shown.erase(sh);
            break;
        }
    takeDirty(src);
    ver++;
}

void deleteView(WidgetView& w) {
    if (w.box) {
        forget(w.box);
        lv_obj_delete(w.box);
    }
    dropBuf(w.content);
    w.box = w.image = w.text = nullptr;
    w.content = nullptr;
}

WidgetView* find(const std::string& id) {
    for (auto& v : views)
        if (v->id == id)
            return v.get();
    return nullptr;
}

WidgetView& viewOf(const std::string& id) {
    if (WidgetView* v = find(id))
        return *v;
    views.push_back(std::make_unique<WidgetView>());
    views.back()->id = id;
    return *views.back();
}

void removeView(const std::string& id) {
    for (auto it = views.begin(); it != views.end(); ++it)
        if ((*it)->id == id) {
            deleteView(**it);
            views.erase(it);
            return;
        }
}

// Видимі пігулки групи зліва направо (за порядком)
std::vector<lv_obj_t*> group(Align a) {
    std::vector<const WidgetView*> ws;
    for (const auto& v : views)
        if (v->align == a && v->box && v->visible())
            ws.push_back(v.get());
    std::stable_sort(ws.begin(), ws.end(), [](const WidgetView* x, const WidgetView* y) { return x->order < y->order; });
    std::vector<lv_obj_t*> g;
    for (const WidgetView* w : ws)
        g.push_back(w->box);
    return g;
}

// Круглий: група — дуга з кутовою шириною span (рад)
float span(const std::vector<lv_obj_t*>& g, float r) {
    float s = 0;
    for (lv_obj_t* o : g)
        s += (lv_obj_get_width(o) + GAP) / r;
    return s;
}

// Зігнути ARGB8888 s по дузі радіуса r: середній рядок картинки лягає на коло, середина — на кут mid (рад, 0 — вгору,
// + — за годинниковою), верх картинки — назовні. ox, oy — де в результаті точка кола на куті mid.
lv_draw_buf_t* bent(const lv_draw_buf_t* s, float r, float mid, int32_t& ox, int32_t& oy) {
    const int32_t w = s->header.w, h = s->header.h;
    const float half = (w / 2.0f + 1) / r;
    const float rIn = r - h / 2.0f - 1, rOut = r + h / 2.0f + 1;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i <= 8; i++) { // рамка сектора: краї й проміжні точки обох дуг
        const float a = mid - half + 2 * half * i / 8;
        for (float rr : {rIn, rOut}) {
            const float x = rr * sinf(a), y = -rr * cosf(a);
            x0 = LV_MIN(x0, x);
            y0 = LV_MIN(y0, y);
            x1 = LV_MAX(x1, x);
            y1 = LV_MAX(y1, y);
        }
    }
    const int32_t X0 = int32_t(floorf(x0)) - 1, Y0 = int32_t(floorf(y0)) - 1;
    const int32_t W = int32_t(ceilf(x1)) - X0 + 2, H = int32_t(ceilf(y1)) - Y0 + 2;
    lv_draw_buf_t* d = lv_draw_buf_create(W, H, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
    if (!d)
        return nullptr;
    auto px = [&](int32_t x, int32_t y) -> lv_color32_t {
        if (uint32_t(x) >= uint32_t(w) || uint32_t(y) >= uint32_t(h))
            return lv_color32_t{0, 0, 0, 0};
        return reinterpret_cast<const lv_color32_t*>(s->data + size_t(y) * s->header.stride)[x];
    };
    for (int32_t y = 0; y < H; y++) {
        auto* row = reinterpret_cast<lv_color32_t*>(d->data + size_t(y) * d->header.stride);
        const float py = Y0 + y + 0.5f;
        for (int32_t x = 0; x < W; x++) {
            const float pxf = X0 + x + 0.5f;
            const float rho = sqrtf(pxf * pxf + py * py);
            const float u = (atan2f(pxf, -py) - mid) * r + w / 2.0f - 0.5f; // координати в джерелі (центри пікселів)
            const float v = (r - rho) + h / 2.0f - 0.5f;
            if (u < -1 || v < -1 || u > w || v > h) {
                row[x] = lv_color32_t{0, 0, 0, 0};
                continue;
            }
            const int32_t sx = int32_t(floorf(u)), sy = int32_t(floorf(v));
            const uint32_t fx = uint32_t((u - sx) * 256), fy = uint32_t((v - sy) * 256);
            const lv_color32_t p[4] = {px(sx, sy), px(sx + 1, sy), px(sx, sy + 1), px(sx + 1, sy + 1)};
            const uint32_t k[4] = {(256 - fx) * (256 - fy), fx * (256 - fy), (256 - fx) * fy, fx * fy}; // сума 65536
            uint32_t A = 0, R = 0, G = 0, B = 0; // альфа-зважено (інакше прозорі краї темнять)
            for (int i = 0; i < 4; i++) {
                const uint32_t wa = (k[i] >> 8) * p[i].alpha;
                A += wa;
                R += wa * p[i].red;
                G += wa * p[i].green;
                B += wa * p[i].blue;
            }
            if (A < 128) {
                row[x] = lv_color32_t{0, 0, 0, 0};
                continue;
            }
            row[x] = lv_color32_t{uint8_t((B + A / 2) / A), uint8_t((G + A / 2) / A), uint8_t((R + A / 2) / A),
                                  uint8_t((A + 128) >> 8)};
        }
    }
    ox = int32_t(lroundf(r * sinf(mid))) - X0;
    oy = int32_t(lroundf(-r * cosf(mid))) - Y0;
    return d;
}

// Показати пігулку src зігнутою по колу r з серединою на куті mid; перезняти, якщо вигляд змінився
void show(lv_obj_t* src, float mid, float r) {
    const Screen& s = screen();
    const int32_t angle = int32_t(lroundf(mid * 1800.0f / 3.14159265f));
    Shown* e = nullptr;
    for (Shown& x : shown)
        if (x.src == src)
            e = &x;
    if (!e) {
        lv_obj_t* img = lv_image_create(root);
        lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
        shown.push_back({src, img, nullptr, INT32_MIN, 0, 0});
        e = &shown.back();
    }
    // Сусід змінив ширину — пігулка лише зсунулась по дузі: до 1.5° не перегинаємо, тільки переносимо
    if (takeDirty(src) || abs(e->angle - angle) > 15 || !e->buf) {
        lv_draw_buf_t* snap = lv_snapshot_take(src, LV_COLOR_FORMAT_ARGB8888);
        int32_t ox = 0, oy = 0;
        lv_draw_buf_t* b = snap ? bent(snap, r, mid, ox, oy) : nullptr;
        if (snap)
            lv_draw_buf_destroy(snap);
        if (b) {
            lv_image_set_src(e->img, b); // спершу нове джерело, потім звільнити старе
            dropBuf(e->buf);
            e->buf = b;
            e->angle = angle;
            e->ox = ox;
            e->oy = oy;
        }
    }
    if (e->buf) {
        const float px = s.w / 2.0f + r * sinf(mid), py = s.h / 2.0f - r * cosf(mid);
        lv_obj_set_pos(e->img, int32_t(lroundf(px)) - e->ox, int32_t(lroundf(py)) - e->oy);
        lv_obj_remove_flag(e->img, LV_OBJ_FLAG_HIDDEN);
    }
}

void placeArc(const std::vector<lv_obj_t*>& g, float start, float r) {
    float a = start;
    for (lv_obj_t* o : g) {
        const float sp = (lv_obj_get_width(o) + GAP) / r;
        show(o, a + sp / 2, r);
        a += sp;
    }
}

// Обрізати групу з дальнього краю (ліва — з початку, права — з кінця), поки fits(); тоді — «...» з того краю
template <typename Fits>
void cut(std::vector<lv_obj_t*>& g, int side, Fits fits) {
    if (fits(g)) {
        setShown(ellipsis[side], false);
        return;
    }
    setShown(ellipsis[side], true);
    lv_obj_update_layout(ellipsis[side]);
    while (!g.empty()) {
        if (side == 0)
            g.erase(g.begin());
        else
            g.pop_back();
        std::vector<lv_obj_t*> t = g;
        if (side == 0)
            t.insert(t.begin(), ellipsis[side]);
        else
            t.push_back(ellipsis[side]);
        if (fits(t) || g.empty()) {
            g = t;
            return;
        }
    }
}

void hideUnplaced(const std::vector<lv_obj_t*>& placed) {
    for (Shown& e : shown) {
        const bool on = std::find(placed.begin(), placed.end(), e.src) != placed.end() &&
                        !lv_obj_has_flag(e.src, LV_OBJ_FLAG_HIDDEN);
        if (!on && !lv_obj_has_flag(e.img, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(e.img, LV_OBJ_FLAG_HIDDEN);
    }
}

void layoutRound() {
    const Screen& s = screen();
    const float r = LV_MIN(s.w, s.h) / 2.0f - 17; // середина рядка — трохи всередині краю
    auto left = group(Align::Left), center = group(Align::Center), right = group(Align::Right);
    const float half = span(center, r) / 2;
    const float gap = center.empty() ? GROUP_GAP / 2 : GROUP_GAP;
    cut(left, 0, [&](const std::vector<lv_obj_t*>& g) { return half + gap + span(g, r) <= LIMIT; });
    cut(right, 1, [&](const std::vector<lv_obj_t*>& g) { return half + gap + span(g, r) <= LIMIT; });
    std::vector<lv_obj_t*> placed;
    for (const auto* g : {&left, &center, &right})
        placed.insert(placed.end(), g->begin(), g->end());
    hideUnplaced(placed);
    placeArc(center, -half, r);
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

void placeRow(const std::vector<lv_obj_t*>& g, int32_t x) {
    for (lv_obj_t* o : g) {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(o, LV_ALIGN_LEFT_MID, x, 0);
        x += lv_obj_get_width(o) + GAP;
    }
}

int32_t rowWidth(const std::vector<lv_obj_t*>& g) {
    int32_t w = 0;
    for (size_t i = 0; i < g.size(); i++)
        w += lv_obj_get_width(g[i]) + (i + 1 < g.size() ? GAP : 0);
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
    for (const auto& v : views) // схований віджет (порожній кадр) і той, що не вліз, — не на смужці
        if (v->box)
            lv_obj_set_flag(v->box, LV_OBJ_FLAG_HIDDEN, true);
    auto left = group(Align::Left), center = group(Align::Center), right = group(Align::Right);
    const int32_t inset = sideInset();
    const int32_t cw = rowWidth(center);
    int32_t leftAvail, rightAvail;
    if (center.empty()) {
        leftAvail = rightAvail = (s.w - 2 * inset - GAP) / 2;
    } else {
        const int32_t cx = (s.w - cw) / 2;
        leftAvail = cx - GAP - inset;
        rightAvail = s.w - inset - (cx + cw) - GAP;
    }
    cut(left, 0, [&](const std::vector<lv_obj_t*>& g) { return rowWidth(g) <= leftAvail; });
    cut(right, 1, [&](const std::vector<lv_obj_t*>& g) { return rowWidth(g) <= rightAvail; });
    placeRow(left, inset);
    placeRow(center, (s.w - cw) / 2);
    placeRow(right, s.w - inset - rowWidth(right));
}

void relayout() {
    if (!root)
        return;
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

// Розкладку — не на кожен кадр віджета, а раз наприкінці циклу LVGL
bool relayoutPosted = false;
void relayoutSoon() {
    if (relayoutPosted)
        return;
    relayoutPosted = true;
    lv_timer_t* t = lv_timer_create(
        [](lv_timer_t*) {
            relayoutPosted = false;
            relayout();
        },
        0, nullptr);
    lv_timer_set_repeat_count(t, 1);
}

// Пігулка віджета (створюється при першому кадрі / тексті)
void ensureBox(WidgetView& w, bool text) {
    if (w.box)
        return;
    w.box = box(host());
    if (text)
        w.text = label(w.box, lv_color_white());
    else
        w.image = lv_image_create(w.box);
    lv_obj_add_flag(w.box, LV_OBJ_FLAG_HIDDEN); // показує розкладка
    if (srcScr)
        lv_obj_remove_flag(w.box, LV_OBJ_FLAG_HIDDEN); // круглий: на невидимому екрані — для знімка
}

// Кадр Lua-віджета (під Lock): обрізати прозорі краї (по ширині; висота — повна, щоб рядки збігались) і показати;
// nullptr / порожній кадр — сховати
void setFrame(const std::string& id, const lv_draw_buf_t* f) {
    WidgetView* w = find(id);
    if (!w)
        return;
    int32_t x0 = 0, x1 = -1;
    if (f && f->header.cf == LV_COLOR_FORMAT_ARGB8888) {
        const int32_t fw = f->header.w, fh = f->header.h;
        x0 = fw;
        x1 = -1;
        for (int32_t y = 0; y < fh; y++) {
            const auto* row = reinterpret_cast<const lv_color32_t*>(f->data + size_t(y) * f->header.stride);
            for (int32_t x = 0; x < x0; x++)
                if (row[x].alpha) {
                    x0 = x;
                    break;
                }
            for (int32_t x = fw - 1; x > x1; x--)
                if (row[x].alpha) {
                    x1 = x;
                    break;
                }
        }
    }
    if (x1 < x0) { // нічого не намальовано
        if (w->content) {
            if (w->image)
                lv_image_set_src(w->image, nullptr);
            dropBuf(w->content);
            w->content = nullptr;
            if (w->box)
                changed(w->box);
            ver++;
            relayoutSoon();
        }
        return;
    }
    const int32_t cw = x1 - x0 + 1, ch = f->header.h;
    lv_draw_buf_t* old = w->content;
    if (old && int32_t(old->header.w) == cw && int32_t(old->header.h) == ch) {
        bool same = true;
        for (int32_t y = 0; y < ch && same; y++)
            same = memcmp(old->data + size_t(y) * old->header.stride, f->data + size_t(y) * f->header.stride + size_t(x0) * 4,
                          size_t(cw) * 4) == 0;
        if (same)
            return; // кадр той самий — нічого не перезнімати
    }
    lv_draw_buf_t* b = lv_draw_buf_create(cw, ch, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
    if (!b)
        return;
    for (int32_t y = 0; y < ch; y++)
        memcpy(b->data + size_t(y) * b->header.stride, f->data + size_t(y) * f->header.stride + size_t(x0) * 4, size_t(cw) * 4);
    ensureBox(*w, false);
    lv_image_set_src(w->image, b);
    dropBuf(old);
    w->content = b;
    changed(w->box);
    relayoutSoon(); // ширина могла змінитись — сусіди зсуваються
}

// ---------------------------------------------------------------- хост (Lua-віджети)

std::atomic<uint32_t> hostGen{0};
std::atomic<uint32_t> layoutSerial{0};

// Вивід віджета — у журнал; застарілого хоста (після reload) — ні: «interrupted» там нормальне завершення
class LogOutput : public shell::Output {
public:
    LogOutput(uint32_t g, std::string id) : gen(g), prefix("[statusbar] " + id + ": ") {}
    void write(const char* s, size_t n) override {
        if (hostGen.load() != gen)
            return;
        for (size_t i = 0; i < n; i++) {
            if (s[i] == '\n') {
                nilka::os::log("%s%s\n", prefix.c_str(), line.c_str());
                line.clear();
            } else {
                line += s[i];
            }
        }
    }

private:
    uint32_t gen;
    std::string prefix;
    std::string line;
};

struct Running {
    std::string id, path;
    uint32_t gen = 0;
    std::unique_ptr<LogOutput> out;
    luart::Context ctx;
    lua_State* L = nullptr;
    std::atomic<uint32_t> busy{0}; // millis() початку виклику (0 — не виконується)
    std::atomic<uint32_t> limit{0};
    uint32_t due = 0, last = 0;
    bool first = true;
    bool failed = false;
    uint32_t retryAt = 0; // failed: коли пробувати знову
    luart::ConfigValues cfg;
};

luart::ConfigValues configOf(const std::string& path) {
    luart::Manifest m;
    luart::readManifest(path, m);
    return luart::loadConfig(m);
}

void stopWidget(Running& r) {
    if (r.L) {
        luart::close(r.L); // полотно (__gc) ховає кадр
        r.L = nullptr;
    }
}

bool startWidget(Running& r) {
    r.failed = false;
    r.out = std::make_unique<LogOutput>(r.gen, r.id);
    r.ctx.out = r.out.get();
    r.ctx.cwd = nilka::fs::parent(r.path);
    Running* rp = &r;
    r.ctx.aborted = [rp] {
        const uint32_t b = rp->busy.load();
        return hostGen.load() != rp->gen || 
               // різниця — знакова: busy = millis() | 1 може бути на 1 мс попереду
               (b && int32_t(nilka::os::millis() - b) > int32_t(rp->limit.load()));
    };
    const std::string id = r.id;
    const uint32_t gen = r.gen;
    r.ctx.widget = [id, gen](const void* buf) { // під ui::Lock (render / __gc полотна)
        if (hostGen.load() == gen)
            setFrame(id, static_cast<const lv_draw_buf_t*>(buf));
    };
    r.ctx.widgetW = WIDGET_W;
    r.ctx.widgetH = WIDGET_H;
    r.cfg = configOf(r.path);
    r.L = luart::open(&r.ctx);
    if (!r.L)
        return false;
    luart::runString(r.L, "nilka.fps = 1", "=statusbar");
    r.limit = INIT_LIMIT_MS;
    r.busy = nilka::os::millis() | 1;
    const bool ok = luart::runFile(r.L, r.path);
    r.busy = 0;
    if (!ok) {
        stopWidget(r);
        r.failed = true;
        r.retryAt = nilka::os::millis() + RETRY_MS;
        return false;
    }
    r.first = true;
    r.due = 0;
    return true;
}

void stepWidget(Running& r, uint32_t now) {
    uint32_t period = 1000;
    const uint32_t limit = r.first ? INIT_LIMIT_MS : FRAME_LIMIT_MS;
    r.limit = limit;
    r.busy = now | 1;
    const bool ok = luart::frame(r.L, r.first, r.first ? 0 : now - r.last, period);
    const uint32_t spent = nilka::os::millis() - now;
    r.busy = 0;
    r.first = false;
    r.last = now;
    r.due = now + period;
    if (!ok) {
        if (spent >= limit && hostGen.load() == r.gen)
            nilka::os::log("[statusbar] %s: frame took longer than %u ms, stopped\n", r.id.c_str(), unsigned(limit));
        stopWidget(r);
        r.failed = true;
        r.retryAt = nilka::os::millis() + RETRY_MS;
    }
}

std::vector<std::string> splitIds(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i <= s.size()) {
        size_t j = s.find(',', i);
        if (j == std::string::npos)
            j = s.size();
        std::string id = s.substr(i, j - i);
        while (!id.empty() && id.back() == ' ')
            id.pop_back();
        while (!id.empty() && id.front() == ' ')
            id.erase(id.begin());
        if (!id.empty() && std::find(out.begin(), out.end(), id) == out.end())
            out.push_back(id);
        i = j + 1;
    }
    return out;
}

std::string joinIds(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& id : v)
        s += (s.empty() ? "" : ",") + id;
    return s;
}

// Що має працювати: id -> шлях, група, порядок
struct Wanted {
    std::string id, path;
    Align align;
    int order;
};

std::vector<Wanted> wanted() {
    std::map<std::string, std::string> paths;
    for (const Info& i : widgets())
        paths[i.id] = i.path;
    const Layout l = layout();
    std::vector<Wanted> out;
    const std::vector<std::string>* groups[] = {&l.left, &l.center, &l.right};
    for (int g = 0; g < 3; g++) {
        int order = 0;
        for (const std::string& id : *groups[g]) {
            const auto it = paths.find(id);
            if (it == paths.end())
                continue;
            bool dup = false;
            for (const Wanted& w : out)
                dup = dup || w.id == id;
            if (!dup)
                out.push_back({id, it->second, Align(g), order++});
        }
    }
    return out;
}

// Привести набір віджетів до розстановки: зайві — зупинити, нові — запустити, усім — місце
void reconcile(std::vector<std::unique_ptr<Running>>& run, uint32_t gen) {
    const std::vector<Wanted> want = wanted();
    for (auto it = run.begin(); it != run.end();) {
        bool keep = false;
        for (const Wanted& w : want)
            keep = keep || (w.id == (*it)->id && w.path == (*it)->path);
        if (!keep || (*it)->failed) { // невдалі — ще раз (розстановку змінили)
            stopWidget(**it);
            it = run.erase(it);
        } else {
            ++it;
        }
    }
    {
        ui::Lock lock;
        for (auto it = views.begin(); it != views.end();) {
            const std::string& id = (*it)->id;
            bool keep = id.rfind("app:", 0) == 0;
            for (const Wanted& w : want)
                keep = keep || w.id == id;
            if (!keep) {
                deleteView(**it);
                it = views.erase(it);
            } else {
                ++it;
            }
        }
        for (const Wanted& w : want) {
            WidgetView& v = viewOf(w.id);
            v.align = w.align;
            v.order = w.order;
        }
        ver++;
        relayoutSoon();
    }
    for (const Wanted& w : want) {
        bool have = false;
        for (const auto& r : run)
            have = have || r->id == w.id;
        if (have)
            continue;
        if (hostGen.load() != gen)
            return;
        run.push_back(std::make_unique<Running>());
        Running& r = *run.back();
        r.id = w.id;
        r.path = w.path;
        r.gen = gen;
        startWidget(r);
    }
}

void hostTask(void* arg) {
    const uint32_t gen = uint32_t(uintptr_t(arg));
    // Від імені того, хто на екрані: віджети читають його налаштування (~/appdata, ~/.config)
    users::become(users::session().empty() ? users::DEFAULT_USER : users::session());
    std::vector<std::unique_ptr<Running>> run;
    uint32_t seenLayout = layoutSerial.load() - 1, seenConfig = luart::configSerial();
    while (hostGen.load() == gen) {
        if (layoutSerial.load() != seenLayout) {
            seenLayout = layoutSerial.load();
            reconcile(run, gen);
        }
        if (luart::configSerial() != seenConfig) { // змінились налаштування — перезапустити ті віджети, чиї змінились
            seenConfig = luart::configSerial();
            for (auto& r : run)
                if (configOf(r->path) != r->cfg) {
                    stopWidget(*r);
                    startWidget(*r);
                }
        }
        uint32_t now = nilka::os::millis();
        uint32_t wait = 100;
        for (auto& r : run) {
            if (hostGen.load() != gen)
                break;
            if (!r->L) {
                if (r->failed && int32_t(now - r->retryAt) >= 0) { // зупинений — ще одна спроба
                    startWidget(*r);
                    now = nilka::os::millis();
                }
                if (!r->L)
                    continue;
            }
            if (int32_t(now - r->due) >= 0) {
                stepWidget(*r, now);
                now = nilka::os::millis();
            }
            if (r->L && int32_t(r->due - now) < int32_t(wait))
                wait = uint32_t(LV_MAX(0, int32_t(r->due - now)));
        }
        nilka::os::sleepMs(LV_MAX(10u, wait));
    }
    for (auto& r : run) // новий хост уже веде свої; кадри застарілого не діють (gen)
        stopWidget(*r);
}

std::string sessionHome() {
    users::User u;
    return users::find(users::session(), u) ? u.home : std::string();
}

} // namespace

void begin() {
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
    for (lv_obj_t*& e : ellipsis) {
        e = box(host());
        lv_obj_t* l = label(e, lv_color_hex(0xB0B8C0));
        lv_label_set_text(l, "...");
        lv_obj_add_flag(e, LV_OBJ_FLAG_HIDDEN);
    }
    relayout(); // хост запускає вхід (login::applyPersonal -> reload)
}

void resize() {
    if (root)
        relayout();
    ver++;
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

std::vector<Info> widgets() {
    std::map<std::string, Info> byId; // пізніша папка перекриває: свій > пакет > вбудований
    const std::string home = sessionHome();
    const std::string dirs[] = {ROM_DIR, ::pkg::statusbarDir(), home.empty() ? "" : home + "/.local/share/statusbar"};
    for (const std::string& dir : dirs) {
        if (dir.empty())
            continue;
        std::vector<nilka::fs::Entry> list;
        if (!nilka::fs::list(dir, list))
            continue;
        for (const nilka::fs::Entry& e : list) {
            std::string path, id;
            if (e.dir) { // віджет-папка: NAME/NAME.lua
                id = e.name;
                path = dir + "/" + e.name + "/" + e.name + ".lua";
                nilka::fs::Entry st;
                if (!nilka::fs::stat(path, st))
                    continue;
            } else if (e.name.size() > 4 && e.name.compare(e.name.size() - 4, 4, ".lua") == 0) {
                id = e.name.substr(0, e.name.size() - 4);
                path = dir + "/" + e.name;
            } else {
                continue;
            }
            luart::Manifest m;
            luart::readManifest(path, m);
            Info i;
            i.id = id;
            i.path = path;
            i.name = m.title();
            i.icon = m.icon;
            i.desc = m.desc;
            byId[id] = i;
        }
    }
    std::vector<Info> out;
    for (auto& kv : byId)
        out.push_back(kv.second);
    std::sort(out.begin(), out.end(), [](const Info& a, const Info& b) { return a.name < b.name; });
    return out;
}

Layout layout() {
    Layout l;
    l.left = splitIds(users::prefString(NS, "left", DEF_LEFT));
    l.center = splitIds(users::prefString(NS, "center", DEF_CENTER));
    l.right = splitIds(users::prefString(NS, "right", DEF_RIGHT));
    return l;
}

void setLayout(const Layout& l) {
    users::putPrefString(NS, "left", joinIds(l.left));
    users::putPrefString(NS, "center", joinIds(l.center));
    users::putPrefString(NS, "right", joinIds(l.right));
    layoutSerial++;
}

void reload() {
    const uint32_t gen = ++hostGen; // попередній хост бачить aborted і завершується; його кадри вже не діють
    nilka::os::startTask("statusbar", hostTask, reinterpret_cast<void*>(uintptr_t(gen)), 24 * 1024, 1, -1, true);
}

int add(const std::string& text, Align align) {
    if (!root)
        return 0;
    const int id = nextApp++;
    WidgetView& w = viewOf("app:" + std::to_string(id));
    w.align = align;
    w.order = APP_ORDER + id;
    ensureBox(w, true);
    lv_label_set_text(w.text, text.c_str());
    changed(w.box);
    relayoutSoon();
    return id;
}

void setText(int id, const std::string& text) {
    WidgetView* w = find("app:" + std::to_string(id));
    if (!w || !w->text || strcmp(lv_label_get_text(w->text), text.c_str()) == 0)
        return;
    lv_label_set_text(w->text, text.c_str());
    changed(w->box);
    relayoutSoon();
}

void remove(int id) {
    removeView("app:" + std::to_string(id));
    relayoutSoon();
}

} // namespace statusbar
} // namespace ui
