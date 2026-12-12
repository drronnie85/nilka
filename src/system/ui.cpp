#include "ui.h"

#include <algorithm>
#include <vector>

#include <nilka.h>

#include <string.h>

#include <atomic>

#include "appmanager.h"
#include "feedback.h"
#include "notify.h"
#include "screen.h"
#include "screenshot.h"
#include "statusbar.h"
#include "system/wallpaper.h"

using nilka::os::RecursiveMutex;

namespace ui {

namespace {

constexpr int BUF_LINES = 20; // 2 буфери у внутрішній DMA-RAM: 40 рядків — 45..56 КБ, 20 — вдвічі менше
constexpr size_t BUF_BYTES = LV_MAX(NILKA_DISPLAY_WIDTH, NILKA_DISPLAY_HEIGHT) * BUF_LINES * 2; // з поворотом ширина може бути будь-якою

RecursiveMutex* mtx = nullptr;
lv_display_t* disp = nullptr;
lv_indev_t* touchDev = nullptr;
lv_indev_t* encDev = nullptr;
int32_t encDiff = 0; // накопичене для LVGL encoder-indev
bool encEnter = false; // A на Лілці = ENTER
bool firstFrame = true;
void* bufs[2] = {nullptr, nullptr};

// Пряма відправка кадру (pushFrame) ділить із LVGL буфери і колбек завершення DMA
std::atomic<bool> lvglFlushing{false}; // LVGL віддав буфер у DMA і ще не отримав flush_ready
std::atomic<bool> direct{false};
std::atomic<int> pending{0}; // передач pushFrame у польоті
std::atomic<uint32_t> lvglFrames{0}; // кадрів, які LVGL домалював до кінця
uint16_t* captureBuf = nullptr; // captureScreen(): копія кадру (RGB565, порядок CPU) під час повного перемальовування
bool selectHeld = false; // Select+Start — знімок екрана
bool touchHeld = false; // палець на екрані + поворот енкодера — знімок (Knob, кнопок нема)
bool touchShot = false; // знімок цим дотиком уже зроблено: решту поворотів і жестів до відпускання ковтаємо
std::atomic<uint32_t> directFrames{0}; // кадрів через pushFrame

uint32_t tickCb() {
    return nilka::os::millis();
}

void logCb(lv_log_level_t, const char* msg) {
    nilka::os::log("%s", msg);
}

nilka::os::Signal* pushDone = nullptr; // передача шматка pushFrame завершилась (з колбека DMA)

void flushDone(void* ctx) {
    if (direct) {
        pending--;
        pushDone->give();
        return;
    }
    lvglFlushing = false;
    lv_display_flush_ready(static_cast<lv_display_t*>(ctx));
}

void flushCb(lv_display_t* d, const lv_area_t* a, uint8_t* px) {
    if (captureBuf) {
        const int32_t w = lv_area_get_width(a), W = lv_display_get_horizontal_resolution(d);
        const uint16_t* s = reinterpret_cast<const uint16_t*>(px);
        for (int32_t y = a->y1; y <= a->y2; y++, s += w)
            memcpy(captureBuf + size_t(y) * W + a->x1, s, size_t(w) * 2);
    }
    lv_draw_sw_rgb565_swap(px, lv_area_get_size(a));
    while (direct) // pushFrame передає кадр — чекаємо (рідко: лише якщо LVGL щось перемалював під час гри)
        nilka::os::sleepMs(1);
    lvglFlushing = true;
    nilka::display.drawBitmap(a->x1, a->y1, a->x2, a->y2, px);
    if (lv_display_flush_is_last(d))
        lvglFrames++;
    if (firstFrame && lv_display_flush_is_last(d)) {
        firstFrame = false;
        nilka::backlight.set(100); // вмикаємо підсвітку після першого кадру — без «сміття» на старті
    }
}

// Дотик, якого LVGL ще не бачив: якщо LVGL довго рендерить (Lua-шпалери ~170 мс), натискання й відпускання
// встигають статися між двома читаннями — короткий тап губився. dispatchInput запам'ятовує TouchDown, читання
// віддає його хоч раз.
bool touchLatched = false;
int16_t latchX = 0, latchY = 0;

void touchReadCb(lv_indev_t*, lv_indev_data_t* data) {
    int16_t x, y;
    if (touchLatched) {
        touchLatched = false;
        data->point.x = latchX;
        data->point.y = latchY;
        data->state = LV_INDEV_STATE_PRESSED;
        return;
    }
    if (nilka::input.touchState(x, y)) {
        data->point.x = x;
        data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

void encReadCb(lv_indev_t*, lv_indev_data_t* data) {
    data->enc_diff = int16_t(encDiff);
    encDiff = 0;
    data->state = encEnter ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

// Події вводу -> верхній застосунок; необроблене -> LVGL encoder-indev (фокус). Під Lock.
void dispatchInput() {
    nilka::Event e;
    while (nilka::input.poll(e)) {
        feedback::onInput(e);
        if (e.type == nilka::EventType::KeyUp && e.key == nilka::Key::A)
            encEnter = false;
        if (e.key == nilka::Key::Select && (e.type == nilka::EventType::KeyDown || e.type == nilka::EventType::KeyUp))
            selectHeld = e.type == nilka::EventType::KeyDown;
        if (selectHeld && e.type == nilka::EventType::KeyDown && e.key == nilka::Key::Start) {
            screenshotAsync(); // Select+Start, як у Keira
            continue;
        }
        if (e.type == nilka::EventType::TouchDown) {
            touchHeld = true;
            touchLatched = true;
            latchX = e.pt.x;
            latchY = e.pt.y;
        }
        if (e.type == nilka::EventType::TouchUp) {
            touchHeld = false;
            touchShot = false;
        }
        if (e.type == nilka::EventType::Rotate && touchHeld) {
            // Lua-полотно (ігри) — ні: там утримання + енкодер — звичайне керування (asteroids: тяга + поворот)
            App* top = AppManager::top();
            if (!top || strcmp(top->name(), "lua display") != 0) {
                if (!touchShot)
                    screenshotAsync();
                touchShot = true;
            }
        }
        if (touchShot && (e.type == nilka::EventType::Rotate || e.type == nilka::EventType::Gesture))
            continue;
        if (AppManager::dispatch(e))
            continue;
        switch (e.type) {
            case nilka::EventType::Rotate:
                encDiff += e.delta;
                break;
            case nilka::EventType::KeyDown:
            case nilka::EventType::KeyRepeat:
                if (e.action == nilka::Action::Next)
                    encDiff++;
                else if (e.action == nilka::Action::Prev)
                    encDiff--;
                else if (e.key == nilka::Key::A)
                    encEnter = true;
                break;
            default:
                break;
        }
    }
}

void lvglTask(void*) {
    for (;;) {
        uint32_t wait;
        {
            Lock l;
            dispatchInput();
            // pushFrame пише кадр у ті самі буфери, куди LVGL рендерить, — поки йде передача, LVGL не малює
            wait = direct ? 1 : lv_timer_handler();
        }
        if (wait < 2)
            wait = 2;
        if (wait > 10)
            wait = 10; // не рідше за опитування вводу
        nilka::os::sleepMs(wait);
    }
}

} // namespace

// Чекати, поки у польоті лишиться не більше n передач; false — тайм-аут (передача зірвалась)
// Чекати сигналу з колбека DMA, а не sleepMs(1): шматок 20 рядків іде ~0.6 мс, а сон — 1-2 мс (тік),
// повний кадр займав ~40 мс замість ~11
bool waitPending(int n) {
    const uint32_t t0 = nilka::os::millis();
    while (pending > n) {
        if (nilka::os::millis() - t0 > 500)
            return false;
        pushDone->wait(10); // сигнал міг лишитись від попереднього шматка — тоді просто перевіримо ще раз
    }
    return true;
}

// Статусбар для pushFrame (круглий): знімок віджетів, розкладений на відрізки непрозорих пікселів. pushCopy
// змішує їх у кожен шматок сам — кадр іде суцільними шматками, без нарізки навколо віджетів і без перемальовування
// під ними засобами LVGL (повернуті віджети — ~40 мс на кадр). Перебудова — коли змінився statusbar::version().
struct OvRun {
    int16_t y, x, n; // екран
    uint32_t off; // перший піксель в ovPx
};
std::vector<OvRun> ovRuns; // зверху вниз
std::vector<uint32_t> ovPx; // (alpha << 16) | RGB565
uint32_t ovVersion = 0;
bool ovValid = false;
lv_area_t ovBox = {0, 0, -1, -1}; // рамка всіх відрізків (порожня — x2 < x1)
uint32_t ovStreamMs = 0; // останній кадр pushFrame з накладкою
bool ovUse = false; // поточний pushFrame змішує статусбар

bool buildOverlay() {
    ovRuns.clear();
    ovPx.clear();
    std::vector<statusbar::Piece> ps;
    statusbar::pieces(ps);
    const int32_t sw = nilka::display.width(), sh = nilka::display.height();
    for (const statusbar::Piece& pc : ps) {
        const lv_draw_buf_t* b = pc.buf;
        const int32_t w = b->header.w, h = b->header.h;
        for (int32_t y = 0; y < h; y++) {
            const int32_t sy = y + pc.y;
            if (sy < 0 || sy >= sh)
                continue;
            const auto* p = reinterpret_cast<const lv_color32_t*>(b->data + size_t(y) * b->header.stride);
            for (int32_t x = 0; x < w;) {
                if (p[x].alpha == 0 || x + pc.x < 0 || x + pc.x >= sw) {
                    x++;
                    continue;
                }
                const int32_t start = x;
                const uint32_t off = uint32_t(ovPx.size());
                for (; x < w && p[x].alpha != 0 && x + pc.x < sw; x++) {
                    const lv_color32_t c = p[x];
                    const uint32_t v = uint32_t((c.red & 0xF8) << 8 | (c.green & 0xFC) << 3 | c.blue >> 3);
                    ovPx.push_back(uint32_t(c.alpha) << 16 | v);
                }
                ovRuns.push_back({int16_t(sy), int16_t(start + pc.x), int16_t(x - start), off});
            }
        }
    }
    ovBox = {0, 0, -1, -1};
    for (const OvRun& r : ovRuns) {
        if (ovBox.x2 < ovBox.x1) {
            ovBox = {r.x, r.y, r.x + r.n - 1, r.y};
            continue;
        }
        ovBox.x1 = LV_MIN(ovBox.x1, int32_t(r.x));
        ovBox.x2 = LV_MAX(ovBox.x2, int32_t(r.x + r.n - 1));
        ovBox.y1 = LV_MIN(ovBox.y1, int32_t(r.y));
        ovBox.y2 = LV_MAX(ovBox.y2, int32_t(r.y));
    }
    // Відрізки — зверху вниз (blendOverlay обриває перегляд на першому нижчому)
    std::stable_sort(ovRuns.begin(), ovRuns.end(), [](const OvRun& a, const OvRun& b) {
        return a.y < b.y;
    });
    return true;
}

// Змішати статусбар у шматок dst (w пікселів у рядку від x1; рядки екрана sy..sy+rows-1; RGB565 з переставленими байтами)
void blendOverlay(uint16_t* dst, int32_t x1, int32_t w, int32_t sy, int32_t rows) {
    for (const OvRun& r : ovRuns) {
        if (r.y < sy)
            continue;
        if (r.y >= sy + rows)
            break;
        const int32_t xs = LV_MAX(int32_t(r.x), x1), xe = LV_MIN(int32_t(r.x) + r.n, x1 + w);
        if (xs >= xe)
            continue;
        uint16_t* d = dst + size_t(r.y - sy) * w + (xs - x1);
        const uint32_t* s = ovPx.data() + r.off + (xs - r.x);
        for (int32_t i = 0; i < xe - xs; i++) {
            const uint32_t a = s[i] >> 16, sv = s[i] & 0xFFFF;
            if (a >= 255) {
                d[i] = uint16_t(sv >> 8 | sv << 8);
                continue;
            }
            const uint32_t dv = uint32_t((d[i] >> 8 | d[i] << 8) & 0xFFFF), na = 255 - a; // без маски d << 8 лишає біти 16..23 (int)
            const uint32_t rr = ((sv >> 11) * a + (dv >> 11) * na) / 255;
            const uint32_t gg = (((sv >> 5) & 63) * a + ((dv >> 5) & 63) * na) / 255;
            const uint32_t bb = ((sv & 31) * a + (dv & 31) * na) / 255;
            const uint32_t v = rr << 11 | gg << 5 | bb;
            d[i] = uint16_t(v >> 8 | v << 8);
        }
    }
}

// ---------------------------------------------------------------- накладка екрана (меню над Lua-шпалерами)
// Поки звичайний екран нерухомий, кадр Lua-шпалер передаємо напряму, а екран (меню) змішуємо самі — LVGL інакше
// складав би шпалери з меню щокадру (~170 мс). Екран знімаємо двічі — на чорному й на білому тлі: різниця дає
// точну альфу кожного пікселя, а знімок на чорному — колір, уже помножений на неї (LVGL 9.3 на прозорий шар
// змішує напівпрозоре неправильно). Будь-яка інвалідація, крім наших власних, — екран змінився: назад до LVGL,
// поки він не постоїть SCR_STABLE_MS.
constexpr uint32_t SCR_STABLE_MS = 300;
std::vector<OvRun> scrRuns;
std::vector<uint32_t> scrPx; // alpha << 16 | RGB565 (колір помножений на альфу)
std::vector<uint32_t> scrRowStart; // відрізки рядка y: scrRuns[scrRowStart[y] .. scrRowStart[y + 1])
lv_obj_t* scrOvScreen = nullptr;
bool scrOvValid = false;
bool scrOvUse = false; // поточна передача змішує екран
uint32_t scrChangedMs = 0;
int ownInvalidation = 0; // > 0 — інвалідації наші (кадр шпалер), екран не змінився

void onDisplayInvalidate(lv_event_t* e) {
    if (ownInvalidation > 0)
        return;
    const auto* a = static_cast<const lv_area_t*>(lv_event_get_param(e));
    if (a && a->x1 == 0 && a->x2 == 0 && a->y1 == 0)
        return; // не інвалідація: так LVGL у кожному рендері питає округлення висоти буфера (get_max_row)
    if (a && !screen().round && a->y2 < statusbar::HEIGHT)
        return; // смужка статусбару — її pushFrame складає окремо
    scrChangedMs = nilka::os::millis();
    scrOvValid = false;
}

bool buildScreenOverlay(lv_obj_t* scr) {
    scrRuns.clear();
    scrPx.clear();
    scrRowStart.clear();
    lv_display_enable_invalidation(disp, false);
    const lv_color_t bc = lv_obj_get_style_bg_color(scr, 0);
    const lv_opa_t bo = lv_obj_get_style_bg_opa(scr, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_draw_buf_t* black = lv_snapshot_take(scr, LV_COLOR_FORMAT_XRGB8888);
    lv_obj_set_style_bg_color(scr, lv_color_white(), 0);
    lv_draw_buf_t* white = black ? lv_snapshot_take(scr, LV_COLOR_FORMAT_XRGB8888) : nullptr;
    lv_obj_set_style_bg_color(scr, bc, 0);
    lv_obj_set_style_bg_opa(scr, bo, 0);
    lv_display_enable_invalidation(disp, true);
    bool ok = black && white && black->header.w == white->header.w && black->header.h == white->header.h;
    if (ok) {
        lv_area_t c;
        lv_obj_get_coords(scr, &c);
        const int32_t w = black->header.w, h = black->header.h, sh = nilka::display.height();
        scrRowStart.assign(size_t(sh) + 1, 0);
        int32_t lastY = -1;
        for (int32_t y = 0; y < h; y++) {
            const int32_t sy = y + c.y1;
            if (sy < 0 || sy >= sh)
                continue;
            for (int32_t r = lastY + 1; r <= sy; r++)
                scrRowStart[size_t(r)] = uint32_t(scrRuns.size());
            lastY = sy;
            const auto* pb = reinterpret_cast<const lv_color32_t*>(black->data + size_t(y) * black->header.stride);
            const auto* pw = reinterpret_cast<const lv_color32_t*>(white->data + size_t(y) * white->header.stride);
            auto alpha = [&](int32_t x) -> uint32_t {
                const int32_t d = (pw[x].red - pb[x].red) + (pw[x].green - pb[x].green) + (pw[x].blue - pb[x].blue);
                const int32_t a = 255 - d / 3;
                return uint32_t(a < 0 ? 0 : a > 255 ? 255 : a);
            };
            for (int32_t x = 0; x < w;) {
                if (alpha(x) <= 2) {
                    x++;
                    continue;
                }
                const int32_t start = x;
                const uint32_t off = uint32_t(scrPx.size());
                for (uint32_t a; x < w && (a = alpha(x)) > 2; x++) {
                    const lv_color32_t p = pb[x];
                    scrPx.push_back(a << 16 | uint32_t((p.red & 0xF8) << 8 | (p.green & 0xFC) << 3 | p.blue >> 3));
                }
                scrRuns.push_back({int16_t(sy), int16_t(start + c.x1), int16_t(x - start), off});
            }
        }
        for (int32_t r = lastY + 1; r <= sh; r++)
            scrRowStart[size_t(r)] = uint32_t(scrRuns.size());
    }
    if (black)
        lv_draw_buf_destroy(black);
    if (white)
        lv_draw_buf_destroy(white);
    scrOvScreen = scr;
    return ok;
}

// Змішати екран (колір помножений на альфу) у шматок dst — як blendOverlay
void blendScreen(uint16_t* dst, int32_t x1, int32_t w, int32_t sy, int32_t rows) {
    const int32_t sh = int32_t(scrRowStart.size()) - 1;
    for (int32_t row = 0; row < rows; row++) {
        const int32_t y = sy + row;
        if (y < 0 || y >= sh)
            continue;
        for (uint32_t k = scrRowStart[size_t(y)]; k < scrRowStart[size_t(y) + 1]; k++) {
            const OvRun& r = scrRuns[k];
            const int32_t xs = LV_MAX(int32_t(r.x), x1), xe = LV_MIN(int32_t(r.x) + r.n, x1 + w);
            if (xs >= xe)
                continue;
            uint16_t* d = dst + size_t(row) * w + (xs - x1);
            const uint32_t* s = scrPx.data() + r.off + (xs - r.x);
            for (int32_t i = 0; i < xe - xs; i++) {
                const uint32_t a = s[i] >> 16, sv = s[i] & 0xFFFF;
                if (a >= 253) {
                    d[i] = uint16_t(sv >> 8 | sv << 8);
                    continue;
                }
                const uint32_t dv = uint32_t((d[i] >> 8 | d[i] << 8) & 0xFFFF), na = 255 - a;
                const uint32_t rr = LV_MIN(31u, (sv >> 11) + ((dv >> 11) * na + 127) / 255);
                const uint32_t gg = LV_MIN(63u, ((sv >> 5) & 63) + (((dv >> 5) & 63) * na + 127) / 255);
                const uint32_t bb = LV_MIN(31u, (sv & 31) + ((dv & 31) * na + 127) / 255);
                const uint32_t v = rr << 11 | gg << 5 | bb;
                d[i] = uint16_t(v >> 8 | v << 8);
            }
        }
    }
}

// Прямокутник a (у межах екрана) шматками через буфери LVGL (внутрішня DMA-RAM; LVGL зараз стоїть): у буфер
// вміщається BUF_LINES повних рядків — вужчих більше. Копія шматка перекривається з передачею попереднього.
void pushCopy(const void* px, lv_area_t a, int32_t oy) {
    // Парні межі по x — про всяк випадок для контролера (зайві пікселі беремо з того ж кадру)
    a.x1 &= ~1;
    const int32_t sw = nilka::display.width();
    a.x2 = LV_MIN(a.x2 | 1, sw - 1);
    const int32_t w = a.x2 - a.x1 + 1;
    const int32_t perChunk = int32_t(BUF_BYTES / (size_t(w) * 2));
    const auto* src = static_cast<const uint16_t*>(px);
    pending = 0;
    for (int32_t y = a.y1, k = 0; y <= a.y2; y += perChunk, k++) {
        const int32_t rows = LV_MIN(perChunk, a.y2 - y + 1);
        if (!waitPending(1)) // буфер k&1 звільниться, коли завершиться передача k-2
            break;
        auto* dst = static_cast<uint16_t*>(bufs[k & 1]);
        // На всю ширину рядки суцільні — одна копія DMA (повз кеш: Lua з купою в PSRAM не сповільнюється вчетверо)
        if (w != sw || !nilka::os::dmaCopy(dst, src + size_t(y) * sw, size_t(rows) * w * 2))
            for (int32_t r = 0; r < rows; r++)
                memcpy(dst + size_t(r) * w, src + size_t(y + r) * sw + a.x1, size_t(w) * 2);
        if (scrOvUse)
            blendScreen(dst, a.x1, w, y + oy, rows);
        if (ovUse)
            blendOverlay(dst, a.x1, w, y + oy, rows);
        pending++;
        if (!nilka::display.drawBitmap(a.x1, y + oy, a.x2, y + oy + rows - 1, dst))
            pending--;
    }
    if (!waitPending(0)) {
        nilka::os::log("[ui] pushFrame: timeout\n");
        pending = 0;
    }
}

// a мінус boxes -> прямокутники (зверху вниз): зрізи за межами boxes по y, у кожному — вільні відрізки по x
void subtract(const lv_area_t& a, const std::vector<lv_area_t>& boxes, std::vector<lv_area_t>& out) {
    std::vector<int32_t> ys{a.y1, a.y2 + 1};
    for (const lv_area_t& b : boxes) {
        if (b.y1 > a.y1 && b.y1 <= a.y2)
            ys.push_back(b.y1);
        if (b.y2 + 1 > a.y1 && b.y2 + 1 <= a.y2)
            ys.push_back(b.y2 + 1);
    }
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
    std::vector<std::pair<int32_t, int32_t>> blocked;
    for (size_t i = 0; i + 1 < ys.size(); i++) {
        const int32_t y1 = ys[i], y2 = ys[i + 1] - 1;
        blocked.clear();
        for (const lv_area_t& b : boxes)
            if (b.y1 <= y1 && b.y2 >= y2 && b.x2 >= a.x1 && b.x1 <= a.x2)
                blocked.push_back({b.x1, b.x2});
        std::sort(blocked.begin(), blocked.end());
        int32_t x = a.x1;
        for (const auto& bx : blocked) {
            if (bx.first > x)
                out.push_back({x, y1, bx.first - 1, y2});
            x = LV_MAX(x, bx.second + 1);
        }
        if (x <= a.x2)
            out.push_back({x, y1, a.x2, y2});
    }
}

// Знімки кадру під віджетами статусбару: перемальовувати віджет (LVGL, з поворотом — дорого) лише коли під ним
// справді змінились пікселі, а не щоразу, як рамка змін кадру його зачепила
struct Snap {
    lv_area_t a; // у координатах екрана
    uint32_t hash; // FNV-1a пікселів під віджетом — без копії (копії з'їдали внутрішню RAM)
};
std::vector<Snap> snaps;
lv_obj_t* snapCanvas = nullptr;

// true — пікселі кадру в b (екран; кадр зсунутий на oy, ширина stride) змінились відтоді, як їх бачив LVGL
bool changedUnder(const lv_area_t& b, const uint16_t* frame, int32_t stride, int32_t oy) {
    uint32_t h = 2166136261u;
    for (int32_t y = b.y1; y <= b.y2; y++) {
        const uint16_t* row = frame + size_t(y - oy) * stride;
        for (int32_t x = b.x1; x <= b.x2; x++)
            h = (h ^ row[x]) * 16777619u;
    }
    for (Snap& s : snaps) {
        if (s.a.x1 == b.x1 && s.a.y1 == b.y1 && s.a.x2 == b.x2 && s.a.y2 == b.y2) {
            const bool changed = s.hash != h;
            s.hash = h;
            return changed;
        }
    }
    snaps.push_back({b, h});
    return true;
}

bool overlayStreaming() {
    return ovUse && nilka::os::millis() - ovStreamMs < 150;
}

bool pushFrameImpl(lv_obj_t* scr, lv_obj_t* canvas, const void* px, const lv_area_t& area, bool withScreen) {
    std::vector<lv_area_t> boxes, direct_, under; // у координатах екрана
    int32_t oy;
    {
        Lock l;
        // Лише коли екран уже показаний і не анімується — інакше LVGL малює щось інше
        if (lv_screen_active() != scr || lv_display_get_screen_prev(disp) != nullptr)
            return false;
        if (withScreen && (!lv_obj_is_valid(canvas) || !scrOvValid || scrOvScreen != scr))
            return false; // екран змінився, поки ми не тримали Lock
        // Повідомлення поверх — хай LVGL складе кадр сам, інакше ми б його затерли
        if (notifyActive())
            return false;
        lv_area_t c;
        lv_obj_get_coords(canvas, &c);
        oy = c.y1;
        const lv_area_t abs = {area.x1, area.y1 + oy, area.x2, area.y2 + oy};
        // Круглий: статусбар змішуємо самі (знімок) — кадр цілим прямокутником
        ovUse = false;
        lv_area_t extra = {0, 0, -1, -1}; // статусбар змінився — передати й смугу, де він був / став
        if (screen().round && statusbar::visible()) {
            if (!ovValid || ovVersion != statusbar::version()) {
                extra = ovValid ? ovBox : extra;
                ovVersion = statusbar::version();
                ovValid = buildOverlay();
            }
            ovUse = ovValid;
            if (ovUse && ovBox.x2 >= ovBox.x1) {
                if (extra.x2 < extra.x1)
                    extra = ovBox;
                else
                    extra = {LV_MIN(extra.x1, ovBox.x1), LV_MIN(extra.y1, ovBox.y1), LV_MAX(extra.x2, ovBox.x2), LV_MAX(extra.y2, ovBox.y2)};
            }
        }
        // Інакше під віджетами статусбару кадр складає LVGL (полотно + віджет), решту передаємо напряму
        if (ovUse) {
            direct_.push_back(abs);
            ovStreamMs = nilka::os::millis();
            // Смуга статусбару в межах полотна, якщо кадр її не покриває
            const lv_area_t e = {LV_MAX(extra.x1, c.x1), LV_MAX(extra.y1, c.y1), LV_MIN(extra.x2, c.x2), LV_MIN(extra.y2, c.y2)};
            if (e.x1 <= e.x2 && e.y1 <= e.y2 && !(e.x1 >= abs.x1 && e.y1 >= abs.y1 && e.x2 <= abs.x2 && e.y2 <= abs.y2))
                direct_.push_back(e);
        }
        else
            statusbar::covered(boxes);
        if (!ovUse)
            subtract(abs, boxes, direct_);
        if (snapCanvas != canvas || boxes.size() > 16) {
            snaps.clear();
            snapCanvas = canvas;
        }
        if (snaps.size() > 16)
            snaps.clear(); // віджети переїхали — старі знімки не потрібні
        for (const lv_area_t& b : boxes) {
            // Віджет у межах полотна, і рамка змін його зачепила
            const lv_area_t bc = {LV_MAX(b.x1, c.x1), LV_MAX(b.y1, c.y1), LV_MIN(b.x2, c.x2), LV_MIN(b.y2, c.y2)};
            const bool hit = bc.x1 <= bc.x2 && bc.y1 <= bc.y2 && bc.x2 >= abs.x1 && bc.x1 <= abs.x2 && bc.y2 >= abs.y1 && bc.y1 <= abs.y2;
            if (hit && changedUnder(bc, static_cast<const uint16_t*>(px), lv_area_get_width(&c), oy))
                under.push_back(bc);
        }
        if (!direct_.empty()) {
            while (lvglFlushing) {
            } // останній шматок LVGL ще передається
            direct = true; // з цього моменту flushCb LVGL чекає; Lock відпускаємо — Lua малює далі
            scrOvUse = withScreen;
        }
    }
    // Не DMA прямо з PSRAM (psram_dma_direct): PSRAM не встигає за QSPI -> "DMA TX underflow" і зламана шина
    for (lv_area_t r : direct_) {
        r.y1 -= oy;
        r.y2 -= oy;
        pushCopy(px, r, oy);
    }
    direct = false;
    scrOvUse = false;
    if (!under.empty()) {
        Lock l;
        OwnInvalidation own;
        for (const lv_area_t& u : under)
            lv_obj_invalidate_area(canvas, &u);
        // Домалювати одразу, а не наступним циклом LVGL (до ~33 мс) — інакше під віджетами кадр запізнюється
        lv_refr_now(disp);
    }
    directFrames++;
    return true;
}

bool pushFrame(lv_obj_t* scr, lv_obj_t* canvas, const void* px, const lv_area_t& area) {
    return pushFrameImpl(scr, canvas, px, area, false);
}

bool pushWallpaper(lv_obj_t* view, const void* px, const lv_area_t& area) {
    lv_obj_t* scr;
    {
        Lock l;
        scr = lv_screen_active();
        if (lv_display_get_screen_prev(disp) != nullptr || notifyActive() || !lv_obj_is_valid(view))
            return false;
        if (!scrOvValid || scrOvScreen != scr) {
            if (nilka::os::millis() - scrChangedMs < SCR_STABLE_MS)
                return false; // екран ще рухається — хай складає LVGL
            scrOvValid = buildScreenOverlay(scr); // ~230 мс на Knob — раз, коли меню зупинилось
            if (!scrOvValid)
                return false;
        }
    }
    return pushFrameImpl(scr, view, px, area, true);
}

OwnInvalidation::OwnInvalidation() {
    ownInvalidation++;
}

OwnInvalidation::~OwnInvalidation() {
    ownInvalidation--;
}

void frameCounters(uint32_t& lvgl, uint32_t& pushed) {
    lvgl = lvglFrames;
    pushed = directFrames;
}

void begin() {
    mtx = new RecursiveMutex();

    lv_init();
    lv_tick_set_cb(tickCb);
    lv_log_register_print_cb(logCb);

    disp = lv_display_create(nilka::display.width(), nilka::display.height());
    bufs[0] = nilka::os::allocDma(BUF_BYTES);
    bufs[1] = nilka::os::allocDma(BUF_BYTES);
    lv_display_set_buffers(disp, bufs[0], bufs[1], BUF_BYTES, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flushCb);
    lv_display_set_theme(disp, lv_theme_default_init(disp, lv_color_hex(0x2E9BFF), lv_color_hex(0xFF9F2E), true, LV_FONT_DEFAULT));
    pushDone = new nilka::os::Signal();
    nilka::display.setFlushDoneCallback(flushDone, disp);

    touchDev = lv_indev_create();
    lv_indev_set_type(touchDev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touchDev, touchReadCb);

    // Фокус-навігація LVGL (lv_group) — однакова для крутилки і кнопок.
    // Група не призначена: застосунок/AppManager вирішує сам (lv_indev_set_group(ui::encoderIndev(), g)).
    encDev = lv_indev_create();
    lv_indev_set_type(encDev, LV_INDEV_TYPE_ENCODER);
    lv_indev_set_read_cb(encDev, encReadCb);

    lv_display_add_event_cb(disp, onDisplayInvalidate, LV_EVENT_INVALIDATE_AREA, nullptr);
    statusbar::begin(); // таск LVGL ще не запущено — Lock не потрібен

    // 8 КБ переповнювались (рендер + переривання) і псували купу — падіння в чужих мʼютексах
    nilka::os::startTask("lvgl", lvglTask, nullptr, 16384, 2, 1);
}

bool lock(uint32_t timeoutMs) {
    return mtx->lock(timeoutMs);
}

void unlock() {
    mtx->unlock();
}

lv_display_t* display() {
    return disp;
}
lv_indev_t* touchIndev() {
    return touchDev;
}
lv_indev_t* encoderIndev() {
    return encDev;
}

bool captureScreen(uint16_t* buf) {
    Lock l;
    lv_display_t* d = lv_display_get_default();
    if (!d)
        return false;
    captureBuf = buf;
    lv_obj_invalidate(lv_layer_sys()); // шар на весь екран — перемалювати все (з усіма шарами)
    lv_refr_now(d);
    captureBuf = nullptr;
    return true;
}

void post(std::function<void()> fn) {
    auto* p = new std::function<void()>(std::move(fn));
    lv_async_call(
        [](void* d) {
            auto* f = static_cast<std::function<void()>*>(d);
            (*f)();
            delete f;
        },
        p
    );
}

int rotation() {
    return nilka::display.rotation();
}

void setRotation(int r) {
    r &= 3;
    nilka::prefs::putInt("display", "rot", r);
    Lock l;
    const int w0 = nilka::display.width();
    nilka::display.setRotation(uint8_t(r));
    if (nilka::display.width() != w0) {
        // Прямокутний, 90/270: нові розміри LVGL (екрани й шари тягнуться самі), перерозкласти застосунки й статусбар.
        // Меню розкладаються у відсотках; застосунки з піксельною розкладкою в стеку зараз не лежать (поворот — з налаштувань).
        lv_display_set_resolution(disp, nilka::display.width(), nilka::display.height());
        refreshScreen();
        AppManager::relayout();
        statusbar::resize();
        wallpaper::apply(); // нова область вмісту
    }
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
}

} // namespace ui
