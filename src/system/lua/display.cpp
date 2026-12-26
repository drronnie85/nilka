// Lua: display — повноекранне полотно для графіки.
//
//   display.width, display.height, display.round   — розмір і форма екрана (поля)
//   display.rgb(r, g, b) -> color                  — колір 0xRRGGBB (так само можна писати 0xFF8800)
//   display.clear([color])                         — залити задній буфер (за замовчуванням чорним)
//   display.pixel(x, y, color)
//   display.line(x1, y1, x2, y2, color [, width])
//   display.rect(x, y, w, h, color [, radius [, opa]])  display.fill_rect(x, y, w, h, color [, radius [, opa]])
//                                                   — opa 0..255 (за замовчуванням 255): напівпрозорі підкладки
//   display.circle(x, y, r, color)                  display.fill_circle(x, y, r, color)
//   display.arc(x, y, r, start, end, color [, width [, opa [, rounded]]]) — кути в градусах, 0° — праворуч,
//                                                   за годинниковою; r — зовнішній радіус; rounded — круглі кінці
//   display.text(str, x, y, color [, size [, align]]) — size: 14/20/28/48 (найближчий), align: "left"|"center"|"right"
//                                                    (відносно x); y — верх тексту
//   display.text_size(str [, size]) -> w, h
//   display.text_arc(str, cx, cy, r, angle, color [, size]) — текст по дузі кола: середина напису на куті angle
//                                                   (градуси, -90 — угорі, 90 — унизу), літери повернуті по дотичній,
//                                                   читається зліва направо; r — радіус середини рядка
//   display.render()                               — показати кадр (задній буфер -> екран)
//
// controller — ввід (опитування раз на кадр; сумісно з Keira):
//   controller.get_state() -> s   — стан з попереднього виклику (перший виклик відкриває полотно):
//     s.up/down/left/right/a/b/c/d/select/start = {pressed, just_pressed, just_released}
//     s.rotate   — кроки енкодера (+ за годинниковою)
//     s.touch    = {pressed, just_pressed, just_released, x, y}
//     s.gesture  — "tap", "long_press", "swipe_up", ..., "from_top", ..., "to_left", "top_to_bottom", ... або nil (останній за кадр)
//     s.swipe    — напрямок свайпу: "up"/"down"/"left"/"right" або nil
//     s.next/prev — кроки «далі/назад» (енкодер; стрілки з автоповтором), s.activate/back/menu — true, якщо були:
//                   семантика ОС — та сама гра на Knob і Лілці
//   controller.caps() -> {keys, encoder, touch, round, keyboard}
//   keyboard.read() -> {key, text, down, repeat, ctrl, shift, alt, code} | nil — подія фізичної клавіатури (черга). Відколи скрипт
//     його кличе, клавіші не вдають кнопок controller (крім Esc = Back без capture_back)
//   nilka.capture_back = true     — Back (B на Лілці, свайп від верху на Knob) іде грі, а не закриває полотно;
//                                   тоді гра виходить сама (os.exit())
//
// Перший виклик відкриває застосунок-полотно поверх поточного. Два буфери кадру в PSRAM (os::allocFrame) у форматі
// RGB565_SWAPPED — порядок байт панелі (передача — лише memcpy). Скрипт малює в задній; render() міняє буфери
// місцями, і таск-відправник передає передній (ui::pushFrame), поки скрипт малює наступний кадр; якщо полотно не на
// екрані — передній показує lv_canvas через LVGL. Back закриває полотно і зупиняє скрипт; завершення скрипта
// закриває полотно (__gc у lua_close).
//
// Дельта («брудні прямокутники»): кожен буфер пам'ятає колір фону (останній clear) і рамку «чорнила» — усе, що
// намальовано поверх фону. clear тим самим кольором чистить лише чорнило; лінива копія після обміну — лише чорнило
// обох буферів; render передає лише рамку чорнила нового кадру разом із показаним (щоб стерти старе). Інший фон,
// невдала передача (полотно було перекрите) — повний кадр.
//
// Малювання — через LVGL (lv_canvas_init_layer на прихованому canvas заднього буфера) під ui::Lock;
// pixel/clear — напряму в буфер (LVGL пише в нього лише всередині наших викликів).
#include "manifest.h"
#include "system/imagecodec.h"
#include <math.h>

#include <algorithm>

#include <stdio.h>
#include <string.h>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <new>
#include <utility>

#include <lua.hpp>
#include <nilka.h>

#include "runtime.h"
#include "system/appmanager.h"
#include "system/keyboard.h"
#include "system/statusbar.h"
#include "system/theme.h"
#include "system/ui.h"

namespace luart {

namespace {

char KEY; // реєстр: userdata зі станом полотна

constexpr lv_area_t NONE = {0, 0, -1, -1}; // порожня рамка

constexpr int KEY_COUNT = int(nilka::Key::Count);
const char* const KEY_NAMES[KEY_COUNT] = {"up", "down", "left", "right", "a", "b", "c", "d", "select", "start"};
const char* const GESTURE_NAMES[] =
    {"tap", "long_press", "swipe_up", "swipe_down", "swipe_left", "swipe_right", "from_top", "from_bottom", "from_left", "from_right", "to_top", "to_bottom", "to_left", "to_right",
     "top_to_bottom", "bottom_to_top", "left_to_right", "right_to_left"};
const char* const ACTION_NAMES[] = {nullptr, "next", "prev", "activate", "back", "menu", "home", "settings"};

struct Button {
    bool pressed = false, down = false, up = false; // down/up — just_pressed/just_released з останнього знімка
    void set(bool p) {
        if (p && !pressed)
            down = true;
        if (!p && pressed)
            up = true;
        pressed = p;
    }
};

// Ввід між двома get_state(): стан + що сталося
struct InputState {
    Button keys[KEY_COUNT];
    Button touch;
    int16_t tx = 0, ty = 0;
    int32_t rotate = 0;
    int gesture = -1;
    uint8_t actions = 0; // біт на nilka::Action
    int32_t next = 0, prev = 0; // кроки Next/Prev (енкодер, стрілки з автоповтором)

    void record(const nilka::Event& e) {
        if (e.action != nilka::Action::None)
            actions |= uint8_t(1u << int(e.action));
        if (e.action == nilka::Action::Next)
            next += e.count();
        else if (e.action == nilka::Action::Prev)
            prev += e.count();
        switch (e.type) {
            case nilka::EventType::KeyDown:
            case nilka::EventType::KeyUp:
                if (int(e.key) < KEY_COUNT)
                    keys[int(e.key)].set(e.type == nilka::EventType::KeyDown);
                break;
            case nilka::EventType::Rotate:
                rotate += e.delta;
                break;
            case nilka::EventType::TouchDown:
            case nilka::EventType::TouchMove:
            case nilka::EventType::TouchUp:
                touch.set(e.type != nilka::EventType::TouchUp);
                tx = e.pt.x;
                ty = e.pt.y;
                break;
            case nilka::EventType::Gesture:
                gesture = int(e.gesture);
                break;
            default:
                break;
        }
    }
    // Після знімка: «що сталося» скидається, «що натиснуто» лишається
    void consume() {
        for (Button& b : keys)
            b.down = b.up = false;
        touch.down = touch.up = false;
        rotate = 0;
        gesture = -1;
        actions = 0;
        next = prev = 0;
    }
};

bool isEmpty(const lv_area_t& a) {
    return a.x1 > a.x2 || a.y1 > a.y2;
}

lv_area_t join(const lv_area_t& a, const lv_area_t& b) {
    if (isEmpty(a))
        return b;
    if (isEmpty(b))
        return a;
    return {LV_MIN(a.x1, b.x1), LV_MIN(a.y1, b.y1), LV_MAX(a.x2, b.x2), LV_MAX(a.y2, b.y2)};
}

// Обрізати до екрана w x h
lv_area_t clip(lv_area_t a, int32_t w, int32_t h) {
    a.x1 = LV_MAX(a.x1, 0);
    a.y1 = LV_MAX(a.y1, 0);
    a.x2 = LV_MIN(a.x2, w - 1);
    a.y2 = LV_MIN(a.y2, h - 1);
    return a;
}

struct KbdEvent {
    nilka::EventType type;
    uint8_t code, mods;
    char text[8];
};

struct Canvas {
    int32_t w = 0, h = 0;
    uint16_t* backMem = nullptr; // сюди малює скрипт
    uint16_t* frontMem = nullptr; // останній готовий кадр: його передає таск-відправник і показує lv_canvas
    lv_draw_buf_t backBuf{};
    lv_draw_buf_t frontBuf{};
    std::atomic<bool> pushing{false}; // кадр у frontMem ще передається
    // Після render() буфери міняються місцями (без копіювання — PSRAM вузьке місце), і задній містить старий кадр.
    // Якщо скрипт далі малює не з clear() — спершу копіюємо останній кадр (лінива копія), щоб малюнок «зберігався».
    bool stale = false;
    std::atomic<bool> quit{false}; // зупинити таск-відправник
    std::atomic<uint32_t> pushMs{0}; // скільки тривала остання передача (для nilka.show_fps)
    // Дельта (поля — лише з потоку скрипта; pushArea читає відправник після pushing = true)
    int64_t backBg = 0, frontBg = 0, shownBg = -1; // фон буфера (значення пікселя), -1 — невідомо
    lv_area_t backInk = NONE, frontInk = NONE, shownInk = NONE; // рамки чорнила; shown — кадр на екрані
    lv_area_t pushArea{}; // що передати
    std::atomic<bool> forceFull{true}; // наступна передача — повний кадр (перша, або після невдалої)
    std::atomic<bool> captureBack{false}; // nilka.capture_back
    std::atomic<bool> spinGestures{true}; // nilka.spin_gestures
    InputState input; // накопичується в CanvasApp::onEvent — лише під ui::Lock
    // Поля нижче — лише під ui::Lock
    bool kbdRead = false; // скрипт читає клавіатуру сам
    std::deque<KbdEvent> kbd;
    lv_obj_t* back = nullptr;
    lv_obj_t* front = nullptr;
    lv_obj_t* scr = nullptr;
    ui::App* app = nullptr;
    // Пишеться під ui::Lock; читається й без нього (canvas() на кожен display.* — LVGL тримає Lock на весь рендер)
    std::atomic<bool> closed{false};
    Context* owner = nullptr; // скрипт, якому сказати «стоп», коли полотно закрили
    bool fullscreen = false;
    bool wallpaper = false; // полотно — шпалери (Context::wallpaper): кадр показує модуль шпалер
    std::function<bool(void*, const int32_t*)> wallpaperHook;
    // Віджет статусбару (Context::widget): один буфер ARGB8888, кадр віддається хуку в render()
    bool argb = false;
    std::function<void(const void*)> widgetHook;

    ~Canvas() {
        nilka::os::freeFrame(backMem);
        nilka::os::freeFrame(frontMem);
    }
    size_t bytes() const {
        return size_t(w) * size_t(h) * (argb ? 4 : 2);
    }
    uint32_t* back32() const {
        return reinterpret_cast<uint32_t*>(backMem);
    }
};

class CanvasApp : public ui::App {
public:
    CanvasApp(std::shared_ptr<Canvas> c, bool fullscreen) : App("lua display"), c(std::move(c)) {
        setFullscreen(fullscreen);
        setWallpaper(false); // полотно непрозоре — шпалери під ним лише гальмували б
    }

    bool spinGestures() const override {
        return c->spinGestures;
    }

protected:
    void onCreate() override {
        lv_obj_t* s = screen();
        lv_obj_set_style_bg_color(s, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
        lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);

        c->back = lv_canvas_create(s);
        lv_canvas_set_draw_buf(c->back, &c->backBuf);
        lv_obj_add_flag(c->back, LV_OBJ_FLAG_HIDDEN);

        c->front = lv_canvas_create(s);
        lv_canvas_set_draw_buf(c->front, &c->frontBuf); // LVGL показує його при анімації/перекриттях
        lv_obj_set_pos(c->front, 0, 0);
        c->scr = s;
    }

    void onDestroy() override {
        c->closed = true;
        c->back = c->front = c->scr = nullptr;
        c->app = nullptr;
        if (c->owner)
            c->owner->killed = true; // закрили (Back) — зупиняємо скрипт
    }

    bool onEvent(const nilka::Event& e) override {
        // Кнопки C і D (Home / Settings на Лілці) — грі: багато ігор і застосунків Keira ними керують. Вихід з
        // полотна — B (без capture_back) або Select+C / Select+D (ui.cpp); жести Home/Settings лишаються ОС.
        if (e.type >= nilka::EventType::KbdDown && e.type <= nilka::EventType::KbdRepeat) {
            if (!c->kbdRead || (e.kbd.code == nilka::kbd::Esc && !c->captureBack))
                return false; // ui перетворить клавішу на кнопку
            if (c->kbd.size() < 64) {
                KbdEvent k{e.type, e.kbd.code, e.kbd.mods, {}};
                snprintf(k.text, sizeof(k.text), "%s", ui::keyboard::text(e).c_str());
                c->kbd.push_back(k);
            }
            return true;
        }
        const bool osKey = (e.type == nilka::EventType::KeyDown || e.type == nilka::EventType::KeyRepeat) &&
                           (e.key == nilka::Key::C || e.key == nilka::Key::D);
        if (!osKey &&
            (e.action == nilka::Action::Back || e.action == nilka::Action::Home || e.action == nilka::Action::Settings) &&
            !c->captureBack)
            return false; // AppManager закриє полотно (Back / Home) -> скрипт зупиниться; Settings — поверх
        c->input.record(e); // ми в LVGL-таску під Lock
        return true;
    }

private:
    std::shared_ptr<Canvas> c; // буфери живуть, доки їх тримає і застосунок, і Lua
};

using Handle = std::shared_ptr<Canvas>;

// Таск-відправник: передає frontMem у дисплей, поки скрипт малює наступний кадр у backMem
void pusher(void* p) {
    auto* hp = static_cast<Handle*>(p);
    Handle c = *hp;
    delete hp;
    while (!c->quit) {
        if (!c->pushing) {
            nilka::os::sleepMs(1);
            continue;
        }
        const uint32_t t0 = nilka::os::millis();
        const lv_area_t a = c->pushArea;
        lv_obj_t* scr;
        lv_obj_t* front;
        bool closed;
        {
            ui::Lock lock;
            closed = c->closed;
            scr = c->scr;
            front = c->front;
        }
        // Полотно не на екрані (анімація, діалог зверху) — хай LVGL перемалює canvas сам
        if (!closed && !ui::pushFrame(scr, front, c->frontMem, a)) {
            c->forceFull = true; // на екрані те, що намалював LVGL — наступного разу весь кадр
            ui::Lock lock;
            if (!c->closed)
                lv_obj_invalidate(c->front);
        }
        c->pushMs = nilka::os::millis() - t0;
        c->pushing = false;
    }
}

int canvasGc(lua_State* L) {
    auto* h = static_cast<Handle*>(lua_touserdata(L, 1));
    {
        ui::Lock lock;
        Canvas* c = h->get();
        c->owner = nullptr;
        c->quit = true;
        if (c->wallpaper && c->wallpaperHook)
            c->wallpaperHook(nullptr, nullptr); // буфери зараз звільняться — прибрати їх з екранів
        if (c->widgetHook)
            c->widgetHook(nullptr);
        if ((c->wallpaper || c->widgetHook) && c->back) {
            lv_obj_delete(c->back);
            c->back = nullptr;
            c->closed = true;
        }
        if (!c->closed && c->app)
            c->app->close();
    }
    h->~Handle();
    return 0;
}

// nilka.fullscreen — полотно на весь екран (без статусбару); за замовчуванням — звичайний застосунок
bool wantFullscreen(lua_State* L) {
    if (context(L)->wallpaper && context(L)->wallpaperFull)
        return true; // заставка — увесь екран
    if (context(L)->wallpaper || context(L)->widget)
        return false; // шпалери — у межах вмісту екрана
    bool v = false;
    if (lua_getglobal(L, "nilka") == LUA_TTABLE) {
        lua_getfield(L, -1, "fullscreen");
        v = lua_toboolean(L, -1);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return v;
}

int32_t canvasWidth() {
    return ui::screen().w;
}

// Прямокутний екран зі статусбаром — смужка зверху не належить полотну
int32_t canvasHeight(bool fullscreen) {
    const ui::Screen& s = ui::screen();
    return s.h - (!s.round && !fullscreen ? ui::statusbar::HEIGHT : 0);
}

// Полотно скрипта (відкриває при першому виклику). Помилка — якщо полотно вже закрили.
Canvas* canvas(lua_State* L) {
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, &KEY) == LUA_TUSERDATA) {
        Canvas* c = static_cast<Handle*>(lua_touserdata(L, -1))->get();
        lua_pop(L, 1);
        if (c->closed)
            luaL_error(L, "interrupted");
        return c;
    }
    lua_pop(L, 1);
    if (!context(L)->wallpaper && !context(L)->widget)
        needScreen(L, "display");

    void* mem = lua_newuserdatauv(L, sizeof(Handle), 0);
    bool ok;
    Canvas* c;
    {
        auto* h = new (mem) Handle(std::make_shared<Canvas>());
        c = h->get();
        c->wallpaper = bool(context(L)->wallpaper);
        if (c->wallpaper)
            c->wallpaperHook = context(L)->wallpaper;
        c->fullscreen = wantFullscreen(L);
        c->w = canvasWidth();
        c->h = canvasHeight(c->fullscreen);
        if (context(L)->widget) {
            c->widgetHook = context(L)->widget;
            c->argb = true;
            c->w = context(L)->widgetW;
            c->h = context(L)->widgetH;
        }
        c->backMem = static_cast<uint16_t*>(nilka::os::allocFrame(c->bytes()));
        if (!c->argb)
            c->frontMem = static_cast<uint16_t*>(nilka::os::allocFrame(c->bytes()));
        ok = c->backMem && (c->argb || c->frontMem);
    }
    // __gc — одразу, щоб навіть при помилці нижче shared_ptr звільнився
    lua_createtable(L, 0, 1);
    lua_pushcfunction(L, canvasGc);
    lua_setfield(L, -2, "__gc");
    lua_setmetatable(L, -2);
    if (!ok)
        luaL_error(L, "display: out of memory");
    lua_rawsetp(L, LUA_REGISTRYINDEX, &KEY);

    memset(c->backMem, 0, c->bytes());
    if (c->argb) {
        // Віджет: прозоре полотно, малювання — прихованим canvas; кадр забирає статусбар (render)
        lv_draw_buf_init(&c->backBuf, c->w, c->h, LV_COLOR_FORMAT_ARGB8888, c->w * 4, c->backMem, c->bytes());
        {
            ui::Lock lock;
            c->back = lv_canvas_create(lv_layer_bottom());
            lv_canvas_set_draw_buf(c->back, &c->backBuf);
            lv_obj_add_flag(c->back, LV_OBJ_FLAG_HIDDEN);
        }
        c->owner = context(L);
        return c;
    }
    memset(c->frontMem, 0, c->bytes());
    lv_draw_buf_init(&c->backBuf, c->w, c->h, LV_COLOR_FORMAT_RGB565_SWAPPED, c->w * 2, c->backMem, c->bytes());
    lv_draw_buf_init(&c->frontBuf, c->w, c->h, LV_COLOR_FORMAT_RGB565_SWAPPED, c->w * 2, c->frontMem, c->bytes());
    if (c->wallpaper) {
        // Шпалери: без застосунку й передачі — кадр (frontBuf) показують зображення на екранах (system/wallpaper).
        // Прихований canvas потрібен для малювання (lv_canvas_init_layer) у задній буфер.
        {
            ui::Lock lock;
            c->back = lv_canvas_create(lv_layer_bottom());
            lv_canvas_set_draw_buf(c->back, &c->backBuf);
            lv_obj_add_flag(c->back, LV_OBJ_FLAG_HIDDEN);
        }
        c->owner = context(L);
        return c;
    }
    {
        ui::Lock lock;
        lua_rawgetp(L, LUA_REGISTRYINDEX, &KEY); // не кидає
        auto* app = new CanvasApp(*static_cast<Handle*>(lua_touserdata(L, -1)), c->fullscreen);
        lua_pop(L, 1);
        c->app = app;
        c->owner = context(L);
        app->setKeepAwake(c->owner->keepAwake);
        c->owner->display = true;
        ui::AppManager::open(app);
        lua_rawgetp(L, LUA_REGISTRYINDEX, &KEY);
        // Стек як у LVGL-таску: pushFrame домальовує смужку під статусбаром (lv_refr_now) прямо в цьому таску
        // Ядро 1 — там LVGL і переривання SPI дисплея: з іншого ядра нова передача могла стартувати, поки ISR
        // попередньої ще не вийшов (flushDone кличеться всередині ISR) -> panic у spi_bus_lock_bg_exit
        nilka::os::startTask("lua push", pusher, new Handle(*static_cast<Handle*>(lua_touserdata(L, -1))), 16384, 2, 1, true); // лише SPI/LVGL, без flash; рендер LVGL (знімки) — з -O2 стек більший
        lua_pop(L, 1);
    }
    return c;
}

// Скопіювати прямокутник a з src у dst (обидва — повний кадр w x h)
void copyArea(Canvas* c, uint16_t* dst, const uint16_t* src, const lv_area_t& a) {
    const size_t n = size_t(a.x2 - a.x1 + 1) * 2; // лише RGB565 (ARGB-полотно віджета буфери не міняє)
    for (int32_t y = a.y1; y <= a.y2; y++)
        memcpy(dst + size_t(y) * c->w + a.x1, src + size_t(y) * c->w + a.x1, n);
}

// Полотно для малювання поверх наявного: якщо буфери щойно поміняли — відновити в задньому останній кадр
// (frontMem відправник лише читає — копіювати можна паралельно). Відрізняються вони лише чорнилом обох.
Canvas* target(lua_State* L) {
    Canvas* c = canvas(L);
    if (c->stale) {
        if (c->backBg >= 0 && c->backBg == c->frontBg) {
            const lv_area_t a = join(c->backInk, c->frontInk);
            if (!isEmpty(a))
                copyArea(c, c->backMem, c->frontMem, a);
        } else {
            memcpy(c->backMem, c->frontMem, c->bytes());
        }
        c->backBg = c->frontBg;
        c->backInk = c->frontInk;
        c->stale = false;
    }
    return c;
}

// Позначити чорнило (з запасом на згладжування)
void ink(Canvas* c, lv_area_t a, int32_t margin = 2) {
    a.x1 -= margin;
    a.y1 -= margin;
    a.x2 += margin;
    a.y2 += margin;
    a = clip(a, c->w, c->h);
    if (!isEmpty(a))
        c->backInk = join(c->backInk, a);
}

// Піксель у форматі буфера (RGB565_SWAPPED — порядок байт панелі)
uint16_t px565(lv_color_t c) {
    const uint16_t v = lv_color_to_u16(c);
    return uint16_t((v >> 8) | (v << 8));
}

// Значення пікселя полотна: RGB565_SWAPPED або ARGB8888 (віджет; непрозорий)
uint32_t pxv(const Canvas* c, lv_color_t col) {
    return c->argb ? (0xFF000000u | (uint32_t(col.red) << 16) | (uint32_t(col.green) << 8) | col.blue) : px565(col);
}

// ARGB8888 з пікселя RGB565_SWAPPED (спрайти на полотні віджета)
uint32_t argbOf565(uint16_t p) {
    const uint16_t v = uint16_t((p >> 8) | (p << 8));
    const uint32_t r = (v >> 11) & 0x1F, g = (v >> 5) & 0x3F, b = v & 0x1F;
    return 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
}

inline void put(Canvas* c, size_t i, uint32_t v) {
    if (c->argb)
        c->back32()[i] = v;
    else
        c->backMem[i] = uint16_t(v);
}

// Координати й розміри: цілі або дробові (відкидаємо дробову частину — Keira-ігри рахують у float)
lua_Integer checkInt(lua_State* L, int i) {
    if (lua_isinteger(L, i))
        return lua_tointeger(L, i);
    return lua_Integer(floor(luaL_checknumber(L, i)));
}

lua_Integer optInt(lua_State* L, int i, lua_Integer def) {
    return lua_isnoneornil(L, i) ? def : checkInt(L, i);
}

lv_color_t color(lua_State* L, int i) {
    return lv_color_hex(uint32_t(luaL_checkinteger(L, i)) & 0xFFFFFF);
}

// Застосунки — завжди Montserrat (розкладка під нього), віджети — шрифт теми
const lv_font_t* font(lua_State* L, int size) {
    const bool widget = bool(context(L)->widget);
    if (size <= 17)
        return widget ? ui::theme::font(14) : &lv_font_montserrat_14;
    if (size <= 24)
        return widget ? ui::theme::font(20) : &lv_font_montserrat_20;
    if (size <= 38)
        return widget ? ui::theme::font(28) : &lv_font_montserrat_28;
    return widget ? ui::theme::font(48) : &lv_font_montserrat_48;
}

// Малювання через LVGL у задній буфер: fn(layer) під Lock (fn не має кидати Lua-помилок)
template <typename Fn>
void draw(Canvas* c, Fn fn) {
    ui::Lock lock;
    if (c->closed)
        return;
    lv_layer_t layer;
    lv_canvas_init_layer(c->back, &layer);
    fn(&layer);
    ui::OwnInvalidation own; // finish_layer інвалідує прихований canvas — це не зміна екрана (знімок меню над шпалерами)
    lv_canvas_finish_layer(c->back, &layer);
}

lv_area_t area(int32_t x, int32_t y, int32_t w, int32_t h) {
    lv_area_t a;
    a.x1 = x;
    a.y1 = y;
    a.x2 = x + w - 1;
    a.y2 = y + h - 1;
    return a;
}

// ---------------------------------------------------------------- функції

int d_rgb(lua_State* L) {
    const lua_Integer r = luaL_checkinteger(L, 1) & 0xFF, g = luaL_checkinteger(L, 2) & 0xFF, b = luaL_checkinteger(L, 3) & 0xFF;
    lua_pushinteger(L, (r << 16) | (g << 8) | b);
    return 1;
}

int d_clear(lua_State* L) {
    Canvas* c = canvas(L);
    if (c->argb) { // віджет: без кольору — прозоре
        const uint32_t v = lua_isnoneornil(L, 1) ? 0 : pxv(c, color(L, 1));
        uint32_t* p = c->back32();
        for (size_t i = 0, n = size_t(c->w) * size_t(c->h); i < n; i++)
            p[i] = v;
        c->backBg = v;
        c->backInk = NONE;
        return 0;
    }
    const uint16_t v = px565(lua_isnoneornil(L, 1) ? lv_color_black() : color(L, 1));
    c->stale = false; // задній усе одно заливаємо — копія не потрібна
    if (c->backBg == int64_t(v)) {
        // Той самий фон — стерти лише чорнило
        const lv_area_t& a = c->backInk;
        if (!isEmpty(a)) {
            for (int32_t y = a.y1; y <= a.y2; y++) {
                uint16_t* p = c->backMem + size_t(y) * c->w;
                for (int32_t x = a.x1; x <= a.x2; x++)
                    p[x] = v;
            }
        }
    } else {
        const size_t n = size_t(c->w) * size_t(c->h);
        // по 2 пікселі за запис (буфер вирівняний, w*h парне для наших екранів)
        uint32_t* p = reinterpret_cast<uint32_t*>(c->backMem);
        const uint32_t v2 = uint32_t(v) | (uint32_t(v) << 16);
        for (size_t i = 0; i < n / 2; i++)
            p[i] = v2;
        if (n & 1)
            c->backMem[n - 1] = v;
        c->backBg = v;
    }
    c->backInk = NONE;
    return 0;
}

int d_pixel(lua_State* L) {
    const lua_Integer x = checkInt(L, 1), y = checkInt(L, 2);
    Canvas* c = target(L);
    const uint32_t v = pxv(c, color(L, 3));
    if (x >= 0 && y >= 0 && x < c->w && y < c->h) {
        put(c, size_t(y) * c->w + x, v);
        ink(c, {int32_t(x), int32_t(y), int32_t(x), int32_t(y)}, 0);
    }
    return 0;
}

// Швидкі шляхи без LVGL (без згладжування) — для дрібних примітивів: кожен виклик через LVGL — Lock, шар,
// диспетчер малювання; сотні ліній / точок за кадр давали ~6 к/с.

// Заповнити прямокутник (уже обрізаний) значенням пікселя
void fillDirect(Canvas* c, const lv_area_t& a, uint32_t v) {
    if (c->argb) {
        for (int32_t y = a.y1; y <= a.y2; y++) {
            uint32_t* p = c->back32() + size_t(y) * c->w;
            for (int32_t x = a.x1; x <= a.x2; x++)
                p[x] = v;
        }
        return;
    }
    for (int32_t y = a.y1; y <= a.y2; y++) {
        uint16_t* p = c->backMem + size_t(y) * c->w;
        for (int32_t x = a.x1; x <= a.x2; x++)
            p[x] = uint16_t(v);
    }
}

// Напівпрозора заливка ARGB-полотна віджета (src-over)
void blendDirect(Canvas* c, const lv_area_t& a, lv_color_t col, uint32_t opa) {
    const uint32_t s[3] = {col.blue, col.green, col.red};
    for (int32_t y = a.y1; y <= a.y2; y++) {
        uint32_t* p = c->back32() + size_t(y) * c->w;
        for (int32_t x = a.x1; x <= a.x2; x++) {
            const uint32_t d = p[x], da = (d >> 24) * (255 - opa) / 255, oa = opa + da;
            uint32_t v = oa << 24;
            for (int k = 0; k < 3; k++)
                v |= ((s[k] * opa + ((d >> (8 * k)) & 0xFF) * da) / oa) << (8 * k);
            p[x] = v;
        }
    }
}

// Обрізати відрізок до [0, w) x [0, h) (Liang–Barsky); false — повністю поза
bool clipLine(double& x0, double& y0, double& x1, double& y1, int32_t w, int32_t h) {
    double t0 = 0, t1 = 1;
    const double dx = x1 - x0, dy = y1 - y0;
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {x0, w - 1 - x0, y0, h - 1 - y0};
    for (int i = 0; i < 4; i++) {
        if (p[i] == 0) {
            if (q[i] < 0)
                return false;
            continue;
        }
        const double r = q[i] / p[i];
        if (p[i] < 0) {
            if (r > t1)
                return false;
            if (r > t0)
                t0 = r;
        } else {
            if (r < t0)
                return false;
            if (r < t1)
                t1 = r;
        }
    }
    const double nx0 = x0 + t0 * dx, ny0 = y0 + t0 * dy;
    x1 = x0 + t1 * dx;
    y1 = y0 + t1 * dy;
    x0 = nx0;
    y0 = ny0;
    return true;
}

// Лінія в 1 піксель (Брезенгем)
void lineDirect(Canvas* c, double fx0, double fy0, double fx1, double fy1, uint32_t v) {
    if (!clipLine(fx0, fy0, fx1, fy1, c->w, c->h))
        return;
    int32_t x0 = int32_t(floor(fx0)), y0 = int32_t(floor(fy0)), x1 = int32_t(floor(fx1)), y1 = int32_t(floor(fy1));
    x0 = LV_CLAMP(0, x0, c->w - 1);
    x1 = LV_CLAMP(0, x1, c->w - 1);
    y0 = LV_CLAMP(0, y0, c->h - 1);
    y1 = LV_CLAMP(0, y1, c->h - 1);
    ink(c, {LV_MIN(x0, x1), LV_MIN(y0, y1), LV_MAX(x0, x1), LV_MAX(y0, y1)}, 0);
    const int32_t dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    const int32_t dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int32_t err = dx + dy;
    for (;;) {
        put(c, size_t(y0) * c->w + x0, v);
        if (x0 == x1 && y0 == y1)
            break;
        const int32_t e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

int d_line(lua_State* L) {
    if (optInt(L, 6, 1) <= 1) {
        const double x0 = luaL_checknumber(L, 1), y0 = luaL_checknumber(L, 2), x1 = luaL_checknumber(L, 3), y1 = luaL_checknumber(L, 4);
        Canvas* c = target(L);
        lineDirect(c, x0, y0, x1, y1, pxv(c, color(L, 5)));
        return 0;
    }
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = lv_value_precise_t(luaL_checknumber(L, 1));
    d.p1.y = lv_value_precise_t(luaL_checknumber(L, 2));
    d.p2.x = lv_value_precise_t(luaL_checknumber(L, 3));
    d.p2.y = lv_value_precise_t(luaL_checknumber(L, 4));
    d.color = color(L, 5);
    d.width = int32_t(optInt(L, 6, 1));
    d.round_start = d.round_end = d.width > 2;
    Canvas* c = target(L);
    ink(c, {int32_t(LV_MIN(d.p1.x, d.p2.x)), int32_t(LV_MIN(d.p1.y, d.p2.y)), int32_t(LV_MAX(d.p1.x, d.p2.x)) + 1, int32_t(LV_MAX(d.p1.y, d.p2.y)) + 1}, d.width / 2 + 2);
    draw(c, [&](lv_layer_t* l) {
        lv_draw_line(l, &d);
    });
    return 0;
}

int rectImpl(lua_State* L, bool fill) {
    const lv_area_t a = area(int32_t(checkInt(L, 1)), int32_t(checkInt(L, 2)), int32_t(checkInt(L, 3)), int32_t(checkInt(L, 4)));
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = int32_t(optInt(L, 6, 0));
    const lv_color_t col = color(L, 5);
    const lv_opa_t opa = lv_opa_t(LV_CLAMP(0, optInt(L, 7, 255), 255));
    if (opa == LV_OPA_TRANSP)
        return 0;
    if (d.radius == 0 && opa == LV_OPA_COVER) { // без LVGL
        Canvas* c = target(L);
        const lv_area_t ca = clip(a, c->w, c->h);
        if (isEmpty(ca))
            return 0;
        ink(c, ca, 0);
        const uint32_t v = pxv(c, col);
        if (fill) {
            fillDirect(c, ca, v);
        } else {
            if (a.y1 >= 0)
                fillDirect(c, {ca.x1, a.y1, ca.x2, a.y1}, v);
            if (a.y2 < c->h && a.y2 != a.y1)
                fillDirect(c, {ca.x1, a.y2, ca.x2, a.y2}, v);
            if (a.x1 >= 0)
                fillDirect(c, {a.x1, ca.y1, a.x1, ca.y2}, v);
            if (a.x2 < c->w && a.x2 != a.x1)
                fillDirect(c, {a.x2, ca.y1, a.x2, ca.y2}, v);
        }
        return 0;
    }
    if (fill && d.radius == 0 && context(L)->widget) { // віджет: згладжені маски з дрібних прямокутників — без Lock і шару LVGL
        Canvas* c = target(L);
        const lv_area_t ca = clip(a, c->w, c->h);
        if (!isEmpty(ca)) {
            ink(c, ca, 0);
            blendDirect(c, ca, col, opa);
        }
        return 0;
    }
    if (fill) {
        d.bg_color = col;
        d.bg_opa = opa;
    } else {
        d.bg_opa = LV_OPA_TRANSP;
        d.border_color = col;
        d.border_width = 1;
        d.border_opa = opa;
    }
    Canvas* c = target(L);
    ink(c, a);
    draw(c, [&](lv_layer_t* l) {
        lv_draw_rect(l, &d, &a);
    });
    return 0;
}

int d_rect(lua_State* L) {
    return rectImpl(L, false);
}

int d_fill_rect(lua_State* L) {
    return rectImpl(L, true);
}

int circleImpl(lua_State* L, bool fill) {
    const int32_t x = int32_t(checkInt(L, 1)), y = int32_t(checkInt(L, 2)), r = int32_t(checkInt(L, 3));
    const lv_color_t col = color(L, 4);
    if (r <= 0)
        return 0;
    const lv_area_t a = area(x - r, y - r, 2 * r + 1, 2 * r + 1);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    if (fill) {
        d.bg_color = col;
        d.bg_opa = LV_OPA_COVER;
    } else {
        d.bg_opa = LV_OPA_TRANSP;
        d.border_color = col;
        d.border_width = 1;
        d.border_opa = LV_OPA_COVER;
    }
    Canvas* c = target(L);
    ink(c, a);
    draw(c, [&](lv_layer_t* l) {
        lv_draw_rect(l, &d, &a);
    });
    return 0;
}

int d_circle(lua_State* L) {
    return circleImpl(L, false);
}

int d_fill_circle(lua_State* L) {
    return circleImpl(L, true);
}

int d_arc(lua_State* L) {
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = int32_t(checkInt(L, 1));
    d.center.y = int32_t(checkInt(L, 2));
    d.radius = uint16_t(checkInt(L, 3));
    d.start_angle = lv_value_precise_t(luaL_checknumber(L, 4));
    d.end_angle = lv_value_precise_t(luaL_checknumber(L, 5));
    d.color = color(L, 6);
    d.width = int32_t(optInt(L, 7, 1));
    d.opa = lv_opa_t(LV_CLAMP(0, optInt(L, 8, 255), 255));
    d.rounded = lua_toboolean(L, 9);
    if (d.opa == LV_OPA_TRANSP)
        return 0;
    Canvas* c = target(L);
    ink(c, area(d.center.x - d.radius, d.center.y - d.radius, 2 * d.radius + 1, 2 * d.radius + 1));
    draw(c, [&](lv_layer_t* l) {
        lv_draw_arc(l, &d);
    });
    return 0;
}

lv_point_t textSize(const char* s, const lv_font_t* f) {
    lv_point_t p;
    lv_text_get_size(&p, s, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return p;
}

int d_text(lua_State* L) {
    const char* s = luaL_checkstring(L, 1);
    int32_t x = int32_t(checkInt(L, 2));
    const int32_t y = int32_t(checkInt(L, 3));
    const lv_color_t col = color(L, 4);
    const lv_font_t* f = font(L, int(optInt(L, 5, 20)));
    static const char* const aligns[] = {"left", "center", "right", nullptr};
    const int align = luaL_checkoption(L, 6, "left", aligns);

    const lv_point_t sz = textSize(s, f);
    if (align == 1)
        x -= sz.x / 2;
    else if (align == 2)
        x -= sz.x;
    const lv_area_t a = area(x, y, sz.x + 1, sz.y);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = s; // рядок у стеку Lua — живий до кінця виклику
    d.font = f;
    d.color = col;
    d.align = align == 1 ? LV_TEXT_ALIGN_CENTER : align == 2 ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT;
    Canvas* c = target(L);
    ink(c, a);
    draw(c, [&](lv_layer_t* l) {
        lv_draw_label(l, &d, &a);
    });
    return 0;
}

// Наступний символ UTF-8 (некоректні байти — як є)
uint32_t utf8Next(const char* s, uint32_t& i) {
    const uint8_t c = uint8_t(s[i]);
    int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    uint32_t cp = n == 3 ? c & 0x07 : n == 2 ? c & 0x0F : n == 1 ? c & 0x1F : c;
    i++;
    while (n-- > 0 && (uint8_t(s[i]) & 0xC0) == 0x80)
        cp = (cp << 6) | (uint8_t(s[i++]) & 0x3F);
    return cp;
}

int d_text_arc(lua_State* L) {
    const char* s = luaL_checkstring(L, 1);
    const float cx = float(luaL_checknumber(L, 2)), cy = float(luaL_checknumber(L, 3));
    const float r = float(luaL_checknumber(L, 4));
    const float angle = float(luaL_checknumber(L, 5));
    const lv_color_t col = color(L, 6);
    const lv_font_t* f = font(L, int(optInt(L, 7, 20)));
    if (r <= 0)
        return 0;
    // Унизу кола (кут 0..180) текст іде проти годинникової (зліва направо), літери головою до центру;
    // угорі — за годинниковою, головою назовні
    const bool bottom = sinf(angle * 3.14159265f / 180.0f) > 0;
    const float dir = bottom ? -1.0f : 1.0f;
    // Точка літери — середина базової лінії; щоб рядок був по центру радіуса r, базова лінія зсунута на пів висоти
    // великої літери (~0.7 кегля) — назовні для нижнього напису, до центру для верхнього
    const float cap = (f->line_height - f->base_line) * 0.72f;
    const float rb = bottom ? r + cap / 2 : r - cap / 2;
    float total = 0;
    for (uint32_t i = 0; s[i];) {
        const uint32_t ch = utf8Next(s, i);
        total += lv_font_get_glyph_width(f, ch, 0);
    }
    float pos = -total / 2; // дуга від середини напису, px
    const float size = float(f->line_height);
    lv_area_t box = {LV_COORD_MAX, LV_COORD_MAX, LV_COORD_MIN, LV_COORD_MIN};
    struct Letter {
        uint32_t ch;
        lv_point_t p;
        int32_t rot;
    };
    Letter letters[64];
    int n = 0;
    for (uint32_t i = 0; s[i] && n < 64;) {
        const uint32_t ch = utf8Next(s, i);
        const float w = float(lv_font_get_glyph_width(f, ch, 0));
        const float a = (angle + dir * (pos + w / 2) / r * 180.0f / 3.14159265f) * 3.14159265f / 180.0f;
        pos += w;
        const float x = cx + rb * cosf(a), y = cy + rb * sinf(a);
        const float deg = a * 180.0f / 3.14159265f + (bottom ? -90.0f : 90.0f);
        letters[n++] = {ch, {int32_t(lroundf(x)), int32_t(lroundf(y))}, int32_t(lroundf(deg * 10.0f))};
        box.x1 = LV_MIN(box.x1, int32_t(x - size));
        box.y1 = LV_MIN(box.y1, int32_t(y - size));
        box.x2 = LV_MAX(box.x2, int32_t(x + size));
        box.y2 = LV_MAX(box.y2, int32_t(y + size));
    }
    if (n == 0)
        return 0;
    Canvas* c = target(L);
    ink(c, box);
    draw(c, [&](lv_layer_t* l) {
        for (int k = 0; k < n; k++) {
            lv_draw_letter_dsc_t d;
            lv_draw_letter_dsc_init(&d);
            d.unicode = letters[k].ch;
            d.font = f;
            d.color = col;
            d.rotation = letters[k].rot;
            lv_draw_letter(l, &d, &letters[k].p);
        }
    });
    return 0;
}

// display.symbol(name) -> рядок значка ("wifi", "battery", "bluetooth", "usb", "bell"...; як @icon) | nil
int d_symbol(lua_State* L) {
    const char* s = symbolByName(luaL_checkstring(L, 1));
    if (!s)
        return 0;
    lua_pushstring(L, s);
    return 1;
}

int d_text_size(lua_State* L) {
    const char* s = luaL_checkstring(L, 1);
    const lv_point_t sz = textSize(s, font(L, int(optInt(L, 2, 20))));
    lua_pushinteger(L, sz.x);
    lua_pushinteger(L, sz.y);
    return 2;
}

// Службове (для nilka.show_fps): тривалість останньої передачі кадру в дисплей, мс
int d_push_ms(lua_State* L) {
    lua_Integer ms = 0;
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, &KEY) == LUA_TUSERDATA)
        ms = static_cast<Handle*>(lua_touserdata(L, -1))->get()->pushMs;
    lua_pop(L, 1);
    lua_pushinteger(L, ms);
    return 1;
}

void syncCapture(lua_State* L, Canvas* c);

// display.width / display.height: розмір відкритого полотна, а до відкриття — яким воно буде
int d_index(lua_State* L) {
    const char* k = lua_tostring(L, 2);
    if (!k)
        return 0;
    const bool w = strcmp(k, "width") == 0;
    if (!w && strcmp(k, "height") != 0)
        return 0;
    Canvas* c = nullptr;
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, &KEY) == LUA_TUSERDATA)
        c = static_cast<Handle*>(lua_touserdata(L, -1))->get();
    lua_pop(L, 1);
    const Context* ctx = context(L);
    if (w)
        lua_pushinteger(L, c ? c->w : ctx->widget ? ctx->widgetW : canvasWidth());
    else
        lua_pushinteger(L, c ? c->h : ctx->widget ? ctx->widgetH : canvasHeight(wantFullscreen(L)));
    return 1;
}

int d_render(lua_State* L) {
    Canvas* c = canvas(L);
    if (c->argb) { // віджет: кадр забирає статусбар (копіює, обрізаючи прозорі краї)
        ui::Lock lock;
        if (!c->closed)
            c->widgetHook(&c->backBuf);
        return 0;
    }
    syncCapture(L, c);
    // Попередній кадр ще передається — чекаємо (зазвичай передача встигає, поки скрипт малює)
    while (c->pushing) {
        if (aborted(L))
            return luaL_error(L, "interrupted");
        nilka::os::sleepMs(1);
    }
    if (c->stale) {
        // Нічого не малювали після попереднього render(): кадр той самий — передавати нічого (хіба весь, якщо треба)
        if (!c->forceFull)
            return 0;
    } else {
        uint16_t* t = c->frontMem;
        c->frontMem = c->backMem;
        c->backMem = t;
        {
            // lv_canvas-и тримають lv_draw_buf_t: міняємо лише вказівники на дані, без invalidate (інакше LVGL
            // перемальовував би весь екран сам)
            ui::Lock lock;
            c->frontBuf.data = reinterpret_cast<uint8_t*>(c->frontMem);
            c->frontBuf.unaligned_data = c->frontMem;
            c->backBuf.data = reinterpret_cast<uint8_t*>(c->backMem);
            c->backBuf.unaligned_data = c->backMem;
            lv_image_cache_drop(&c->frontBuf);
            lv_image_cache_drop(&c->backBuf);
        }
        std::swap(c->frontBg, c->backBg);
        std::swap(c->frontInk, c->backInk);
        c->stale = true;
    }
    if (c->wallpaper) {
        // Показ — лише змінене: напряму з накладеним меню, поки воно нерухоме, інакше засобами LVGL (повний екран шпалер
        // під меню — ~170 мс); поки екран шпалер не видно — скрипт чекає
        const bool full = c->forceFull.exchange(false) || c->frontBg < 0 || c->frontBg != c->shownBg;
        const lv_area_t a = full ? lv_area_t{0, 0, c->w - 1, c->h - 1} : join(c->frontInk, c->shownInk);
        c->shownBg = c->frontBg;
        c->shownInk = c->frontInk;
        if (isEmpty(a))
            return 0;
        const int32_t area[4] = {a.x1, a.y1, a.x2, a.y2};
        for (;;) {
            // Без Lock: шпалери беруть його самі, а кадр передають напряму поза ним (ui::pushWallpaper)
            if (c->wallpaperHook(&c->frontBuf, area))
                break;
            for (int i = 0; i < 10; i++) {
                if (aborted(L))
                    return luaL_error(L, "interrupted");
                nilka::os::sleepMs(10);
            }
        }
        return 0;
    }
    // Що змінилось на екрані: чорнило нового кадру і показаного (там, де було старе, тепер фон)
    const bool full = c->forceFull.exchange(false) || c->frontBg < 0 || c->frontBg != c->shownBg;
    c->pushArea = full ? lv_area_t{0, 0, c->w - 1, c->h - 1} : join(c->frontInk, c->shownInk);
    c->shownBg = c->frontBg;
    c->shownInk = c->frontInk;
    if (isEmpty(c->pushArea))
        return 0; // кадр нічим не відрізняється від показаного
    c->pushing = true;
    return 0;
}

// nilka.capture_back, nilka.spin_gestures -> прапорці для CanvasApp (Lua-стан читаємо лише з потоку скрипта)
void syncCapture(lua_State* L, Canvas* c) {
    bool v = false, spin = true;
    if (lua_getglobal(L, "nilka") == LUA_TTABLE) {
        lua_getfield(L, -1, "capture_back");
        v = lua_toboolean(L, -1);
        lua_pop(L, 1);
        if (lua_getfield(L, -1, "spin_gestures") != LUA_TNIL)
            spin = lua_toboolean(L, -1);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    c->captureBack = v;
    c->spinGestures = spin;
}

void pushButton(lua_State* L, const Button& b) {
    lua_createtable(L, 0, 3);
    lua_pushboolean(L, b.pressed);
    lua_setfield(L, -2, "pressed");
    lua_pushboolean(L, b.down);
    lua_setfield(L, -2, "just_pressed");
    lua_pushboolean(L, b.up);
    lua_setfield(L, -2, "just_released");
}

int c_get_state(lua_State* L) {
    Canvas* c = canvas(L);
    syncCapture(L, c);
    InputState st;
    {
        ui::Lock lock;
        st = c->input;
        c->input.consume();
    }
    lua_createtable(L, 0, KEY_COUNT + 10);
    for (int i = 0; i < KEY_COUNT; i++) {
        pushButton(L, st.keys[i]);
        lua_setfield(L, -2, KEY_NAMES[i]);
    }
    lua_pushinteger(L, st.rotate);
    lua_setfield(L, -2, "rotate");
    pushButton(L, st.touch);
    lua_pushinteger(L, st.tx);
    lua_setfield(L, -2, "x");
    lua_pushinteger(L, st.ty);
    lua_setfield(L, -2, "y");
    lua_setfield(L, -2, "touch");
    if (st.gesture >= 0) {
        lua_pushstring(L, GESTURE_NAMES[st.gesture]);
        lua_setfield(L, -2, "gesture");
        const nilka::Gesture d = nilka::swipeDirection(nilka::Gesture(st.gesture));
        if (d >= nilka::Gesture::SwipeUp && d <= nilka::Gesture::SwipeRight) {
            static const char* const dirs[] = {"up", "down", "left", "right"};
            lua_pushstring(L, dirs[int(d) - int(nilka::Gesture::SwipeUp)]);
            lua_setfield(L, -2, "swipe");
        }
    }
    lua_pushinteger(L, st.next);
    lua_setfield(L, -2, "next");
    lua_pushinteger(L, st.prev);
    lua_setfield(L, -2, "prev");
    for (int a = int(nilka::Action::Activate); a < int(sizeof(ACTION_NAMES) / sizeof(ACTION_NAMES[0])); a++) {
        lua_pushboolean(L, (st.actions >> a) & 1);
        lua_setfield(L, -2, ACTION_NAMES[a]);
    }
    return 1;
}

int c_caps(lua_State* L) {
    const uint8_t caps = nilka::input.caps();
    lua_createtable(L, 0, 4);
    lua_pushboolean(L, caps & nilka::CapKeys);
    lua_setfield(L, -2, "keys");
    lua_pushboolean(L, caps & nilka::CapEncoder);
    lua_setfield(L, -2, "encoder");
    lua_pushboolean(L, caps & nilka::CapTouch);
    lua_setfield(L, -2, "touch");
    lua_pushboolean(L, caps & nilka::CapRoundDisplay);
    lua_setfield(L, -2, "round");
    lua_pushboolean(L, caps & nilka::CapKeyboard);
    lua_setfield(L, -2, "keyboard");
    return 1;
}

// Назва клавіші: літера / цифра / знак розкладки US або "enter", "f1"...
const char* keyName(uint8_t c, char (&tmp)[4]) {
    namespace kbd = nilka::kbd;
    static const char PLAIN[] = "abcdefghijklmnopqrstuvwxyz1234567890"; // 0x04..0x27
    static const char SIGNS[] = "-=[]\\\\;'`,./"; // 0x2D..0x38
    static const char PAD[] = "/*-+ 1234567890."; // 0x54..0x63
    tmp[1] = 0;
    if (c >= kbd::A && c <= kbd::D0) {
        tmp[0] = PLAIN[c - kbd::A];
        return tmp;
    }
    if (c >= kbd::Minus && c <= kbd::Slash) {
        tmp[0] = SIGNS[c - kbd::Minus];
        return tmp;
    }
    if (c >= kbd::F1 && c <= kbd::F12) {
        snprintf(tmp, sizeof(tmp), "f%d", (c - kbd::F1 + 1) % 100);
        return tmp;
    }
    if (c >= kbd::PadSlash && c <= kbd::PadDot && c != kbd::PadEnter) {
        tmp[0] = PAD[c - kbd::PadSlash];
        return tmp;
    }
    static constexpr struct {
        uint8_t code;
        const char* name;
    } NAMES[] = {
        {kbd::Enter, "enter"}, {kbd::PadEnter, "enter"}, {kbd::Esc, "esc"}, {kbd::Backspace, "backspace"}, {kbd::Tab, "tab"},
        {kbd::Space, "space"}, {kbd::Insert, "insert"}, {kbd::Delete, "delete"}, {kbd::Home, "home"}, {kbd::End, "end"},
        {kbd::PageUp, "pgup"}, {kbd::PageDown, "pgdn"}, {kbd::Up, "up"}, {kbd::Down, "down"}, {kbd::Left, "left"},
        {kbd::Right, "right"}, {kbd::Menu, "menu"}, {kbd::LCtrl, "ctrl"}, {kbd::RCtrl, "ctrl"}, {kbd::LShift, "shift"},
        {kbd::RShift, "shift"}, {kbd::LAlt, "alt"}, {kbd::RAlt, "alt"},
    };
    for (const auto& n : NAMES)
        if (n.code == c)
            return n.name;
    return "";
}

} // namespace

int keyboardRead(lua_State* L) {
    Canvas* c = canvas(L);
    syncCapture(L, c);
    KbdEvent ev = {};
    bool got = false;
    {
        ui::Lock lock;
        c->kbdRead = true;
        if (!c->kbd.empty()) {
            ev = c->kbd.front();
            c->kbd.pop_front();
            got = true;
        }
    }
    if (!got) {
        lua_pushnil(L);
        return 1;
    }
    char tmp[4];
    lua_createtable(L, 0, 8);
    lua_pushstring(L, keyName(ev.code, tmp));
    lua_setfield(L, -2, "key");
    lua_pushstring(L, ev.text);
    lua_setfield(L, -2, "text");
    lua_pushinteger(L, ev.code);
    lua_setfield(L, -2, "code");
    lua_pushboolean(L, ev.type != nilka::EventType::KbdUp);
    lua_setfield(L, -2, "down");
    lua_pushboolean(L, ev.type == nilka::EventType::KbdRepeat);
    lua_setfield(L, -2, "repeat");
    lua_pushboolean(L, ev.mods & nilka::kbd::Ctrl);
    lua_setfield(L, -2, "ctrl");
    lua_pushboolean(L, ev.mods & nilka::kbd::Shift);
    lua_setfield(L, -2, "shift");
    lua_pushboolean(L, ev.mods & nilka::kbd::Alt);
    lua_setfield(L, -2, "alt");
    return 1;
}

// ---------------------------------------------------------------- зображення (спрайти)
//
// image.load(path [, transparent]) -> img   — BMP (8/16/24/32 біт), PNG, JPEG baseline (альфа < 128 — прозоро); transparent — колір 0xRRGGBB,
//                                            пікселі якого не малюються
// image.rotate(img, degrees [, blank]) -> img — новий того ж розміру, поворот за годинниковою навколо центру;
//                                            пусті кути — blank (за замовчуванням — прозорий колір img)
// img.width, img.height; img:free() — звільнити одразу (інакше — збирач сміття)
// display.image(img, x, y [, t])             — намалювати (x, y — лівий верхній кут; t — transforms.new():rotate(..), опора — (x, y))

const char* const IMAGE = "nilka.image";
constexpr int32_t NO_KEY = -1;
constexpr uint16_t ALPHA_KEY = 0x1FF8; // magenta (RGB565, переставлений) — для прозорості з альфа-каналу

struct Image {
    int32_t w = 0, h = 0;
    int32_t key = NO_KEY; // прозорий піксель (у форматі буфера) або NO_KEY
    uint16_t* px = nullptr;
};

Image* checkImage(lua_State* L, int i) {
    Image* img = static_cast<Image*>(luaL_checkudata(L, i, IMAGE));
    if (!img->px)
        luaL_error(L, "image is freed");
    return img;
}

// Нове зображення на вершині стеку
Image* newImage(lua_State* L, int32_t w, int32_t h) {
    Image* img = static_cast<Image*>(lua_newuserdatauv(L, sizeof(Image), 0));
    *img = Image();
    luaL_setmetatable(L, IMAGE);
    img->px = static_cast<uint16_t*>(nilka::os::reallocLarge(nullptr, size_t(w) * h * 2));
    if (!img->px)
        luaL_error(L, "image: out of memory (%dx%d)", int(w), int(h));
    img->w = w;
    img->h = h;
    return img;
}

int img_free(lua_State* L) {
    Image* img = static_cast<Image*>(luaL_checkudata(L, 1, IMAGE));
    if (img->px)
        nilka::os::reallocLarge(img->px, 0);
    img->px = nullptr;
    return 0;
}

int img_index(lua_State* L) {
    Image* img = static_cast<Image*>(luaL_checkudata(L, 1, IMAGE));
    const char* k = luaL_checkstring(L, 2);
    if (strcmp(k, "width") == 0)
        lua_pushinteger(L, img->w);
    else if (strcmp(k, "height") == 0)
        lua_pushinteger(L, img->h);
    else if (strcmp(k, "free") == 0)
        lua_pushcfunction(L, img_free);
    else
        lua_pushnil(L);
    return 1;
}

// Приймач декодера: RGBA -> формат буфера; альфа < 128 — прозорий колір (key)
struct ImageSink : ui::image::Sink {
    Image* img;
    bool alpha = false;
    explicit ImageSink(Image* i) : img(i) {
    }
    bool begin(int w, int h) override {
        return w == img->w && h == img->h;
    }
    void block(int x0, int y0, int w, int h, const uint8_t* rgba) override {
        for (int y = 0; y < h; y++) {
            if (y0 + y >= img->h)
                break;
            uint16_t* dst = img->px + size_t(y0 + y) * img->w + x0;
            const uint8_t* s = rgba + size_t(y) * w * 4;
            for (int x = 0; x < w && x0 + x < img->w; x++, s += 4) {
                if (s[3] < 128) {
                    if (img->key < 0)
                        img->key = ALPHA_KEY;
                    dst[x] = uint16_t(img->key);
                } else {
                    dst[x] = px565(lv_color_make(s[0], s[1], s[2]));
                }
            }
        }
    }
};

int optKey(lua_State* L, int i) {
    return lua_isnoneornil(L, i) ? NO_KEY : int32_t(px565(color(L, i)));
}

// (d, n, key) -> img; викликається через lua_pcall з img_load
int imgDecode(lua_State* L) {
    auto* d = static_cast<const uint8_t*>(lua_touserdata(L, 1));
    const size_t n = size_t(lua_tointeger(L, 2));
    int w = 0, h = 0;
    if (!ui::image::size(d, n, w, h))
        return luaL_error(L, "unknown image format (BMP, PNG, JPEG)");
    if (w > 4096 || h > 4096)
        return luaL_error(L, "image too big (%dx%d)", w, h);
    Image* img = newImage(L, w, h);
    img->key = int32_t(lua_tointeger(L, 3));
    char err[96] = "";
    {
        ImageSink sink(img);
        const std::string e = ui::image::decode(d, n, sink);
        snprintf(err, sizeof(err), "%s", e.c_str());
    }
    if (err[0])
        return luaL_error(L, "%s", err);
    return 1;
}

int img_load(lua_State* L) {
    const char* arg = luaL_checkstring(L, 1);
    const int32_t key = optKey(L, 2);
    {
        const std::string p = resolve(L, arg); // C++-рядок — лише в блоці без Lua-помилок
        lua_pushstring(L, p.c_str());
    }
    const char* path = lua_tostring(L, -1);
    size_t n = 0;
    uint8_t* d = ui::image::readFile(path, n);
    if (!d)
        return luaL_error(L, "image.load: can't read %s", path);
    // Помилка Lua (out of memory) не має загубити d — тому newImage викликаємо через захищений шлях
    lua_pushcfunction(L, imgDecode);
    lua_pushlightuserdata(L, d);
    lua_pushinteger(L, lua_Integer(n));
    lua_pushinteger(L, key);
    const int st = lua_pcall(L, 3, 1, 0);
    nilka::os::reallocLarge(d, 0);
    if (st != LUA_OK)
        return luaL_error(L, "image.load %s: %s", path, lua_tostring(L, -1));
    return 1;
}

int img_rotate(lua_State* L) {
    Image* src = checkImage(L, 1);
    const double deg = luaL_checknumber(L, 2);
    const int32_t blank = lua_isnoneornil(L, 3) ? (src->key >= 0 ? src->key : 0) : optKey(L, 3);
    Image* dst = newImage(L, src->w, src->h);
    src = checkImage(L, 1); // newImage міг запустити збирач — src той самий userdata, але перечитаємо
    dst->key = lua_isnoneornil(L, 3) ? src->key : blank;
    const double rad = deg * 3.14159265358979 / 180.0;
    const float cs = float(cos(rad)), sn = float(sin(rad));
    const float cx = (src->w - 1) / 2.0f, cy = (src->h - 1) / 2.0f;
    for (int32_t y = 0; y < dst->h; y++) {
        const float dy = y - cy;
        uint16_t* out = dst->px + size_t(y) * dst->w;
        for (int32_t x = 0; x < dst->w; x++) {
            const float dx = x - cx;
            // Зворотний поворот: звідки в джерелі береться піксель
            const int32_t sx = int32_t(lroundf(dx * cs + dy * sn + cx));
            const int32_t sy = int32_t(lroundf(-dx * sn + dy * cs + cy));
            out[x] = sx >= 0 && sy >= 0 && sx < src->w && sy < src->h ? src->px[size_t(sy) * src->w + sx] : uint16_t(blank);
        }
    }
    return 1;
}

double field(lua_State* L, int t, const char* k, double def) {
    lua_getfield(L, t, k);
    const double v = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : def;
    lua_pop(L, 1);
    return v;
}

// display.image(img, x, y, t): t — transforms (a b / c d); (x, y) — куди потрапляє лівий верхній кут (точка опори)
int imageTransformed(lua_State* L, Image* img, int32_t x0, int32_t y0, Canvas* c) {
    const double a = field(L, 4, "a", 1), b = field(L, 4, "b", 0), cc = field(L, 4, "c", 0), d = field(L, 4, "d", 1);
    const double det = a * d - b * cc;
    if (det == 0)
        return 0;
    const double ia = d / det, ib = -b / det, ic = -cc / det, id = a / det;
    // Рамка перетворених кутів
    double minX = 0, maxX = 0, minY = 0, maxY = 0;
    const double cx[] = {0, double(img->w), 0, double(img->w)}, cy[] = {0, 0, double(img->h), double(img->h)};
    for (int i = 0; i < 4; i++) {
        const double tx = a * cx[i] + b * cy[i], ty = cc * cx[i] + d * cy[i];
        minX = i ? std::min(minX, tx) : tx;
        maxX = i ? std::max(maxX, tx) : tx;
        minY = i ? std::min(minY, ty) : ty;
        maxY = i ? std::max(maxY, ty) : ty;
    }
    const lv_area_t box = clip(area(x0 + int32_t(floor(minX)), y0 + int32_t(floor(minY)), int32_t(ceil(maxX - floor(minX))) + 1,
                                    int32_t(ceil(maxY - floor(minY))) + 1),
                               c->w, c->h);
    if (isEmpty(box))
        return 0;
    ink(c, box, 0);
    const bool keyed = img->key >= 0;
    const uint16_t key = uint16_t(img->key);
    for (int32_t y = box.y1; y <= box.y2; y++) {
        const double dy = y - y0 + 0.5;
        const size_t row = size_t(y) * c->w;
        for (int32_t x = box.x1; x <= box.x2; x++) {
            const double dx = x - x0 + 0.5;
            const int32_t sx = int32_t(floor(ia * dx + ib * dy)), sy = int32_t(floor(ic * dx + id * dy));
            if (sx < 0 || sy < 0 || sx >= img->w || sy >= img->h)
                continue;
            const uint16_t p = img->px[size_t(sy) * img->w + sx];
            if (!keyed || p != key)
                put(c, row + x, c->argb ? argbOf565(p) : p);
        }
    }
    return 0;
}

int d_image(lua_State* L) {
    Image* img = checkImage(L, 1);
    const int32_t x0 = int32_t(checkInt(L, 2)), y0 = int32_t(checkInt(L, 3));
    Canvas* c = target(L);
    if (lua_istable(L, 4))
        return imageTransformed(L, img, x0, y0, c);
    const lv_area_t a = clip(area(x0, y0, img->w, img->h), c->w, c->h);
    if (isEmpty(a))
        return 0;
    ink(c, a, 0);
    const bool keyed = img->key >= 0;
    const uint16_t key = uint16_t(img->key);
    for (int32_t y = a.y1; y <= a.y2; y++) {
        const uint16_t* s = img->px + size_t(y - y0) * img->w + (a.x1 - x0);
        const int32_t n = a.x2 - a.x1 + 1;
        if (c->argb) {
            uint32_t* d = c->back32() + size_t(y) * c->w + a.x1;
            for (int32_t i = 0; i < n; i++)
                if (!keyed || s[i] != key)
                    d[i] = argbOf565(s[i]);
            continue;
        }
        uint16_t* d = c->backMem + size_t(y) * c->w + a.x1;
        if (!keyed) {
            memcpy(d, s, size_t(n) * 2);
        } else {
            for (int32_t i = 0; i < n; i++)
                if (s[i] != key)
                    d[i] = s[i];
        }
    }
    return 0;
}

static void openImage(lua_State* L) {
    luaL_newmetatable(L, IMAGE);
    lua_pushcfunction(L, img_index);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, img_free);
    lua_setfield(L, -2, "__gc");
    lua_pop(L, 1);
    static const luaL_Reg fns[] = {
        {"load", img_load},
        {"rotate", img_rotate},
        {nullptr, nullptr},
    };
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
    lua_setglobal(L, "image");
}

static void openDisplay(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"rgb", d_rgb},
        {"clear", d_clear},
        {"pixel", d_pixel},
        {"line", d_line},
        {"rect", d_rect},
        {"fill_rect", d_fill_rect},
        {"circle", d_circle},
        {"fill_circle", d_fill_circle},
        {"arc", d_arc},
        {"text", d_text},
        {"text_size", d_text_size},
        {"symbol", d_symbol},
        {"text_arc", d_text_arc},
        {"image", d_image},
        {"render", d_render},
        {"_push_ms", d_push_ms},
        {nullptr, nullptr},
    };
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
    lua_pushboolean(L, ui::screen().round);
    lua_setfield(L, -2, "round");
    // width/height — через __index: висота залежить від nilka.fullscreen (на прямокутному — смужка статусбару);
    // імена KeiraOS (fill_screen, print...) — за потребою
    lazyFields(L, KEIRA_DISPLAY, keiraDisplay, d_index);
    lua_setglobal(L, "display");
}

static void openController(lua_State* L) {
    static const luaL_Reg ctl[] = {
        {"get_state", c_get_state},
        {"caps", c_caps},
        {nullptr, nullptr},
    };
    lua_newtable(L);
    luaL_setfuncs(L, ctl, 0);
    lua_setglobal(L, "controller");
}

void setCanvas(lua_State* L) {
    if (!lua_isuserdata(L, -1)) {
        lua_pop(L, 1);
        lua_pushnil(L);
    }
    lua_rawsetp(L, LUA_REGISTRYINDEX, &KEY);
}

void takeCanvas(lua_State* L) {
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, &KEY) != LUA_TUSERDATA) {
        lua_pop(L, 1);
        lua_pushboolean(L, 0);
    }
    lua_pushnil(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &KEY);
}

void closeCanvas(lua_State* L) {
    if (lua_isuserdata(L, -1)) {
        lua_pushcfunction(L, canvasGc);
        lua_pushvalue(L, -2);
        lua_call(L, 1, 0);
        lua_pushnil(L); // без метатаблиці __gc удруге не спрацює
        lua_setmetatable(L, -2);
    }
    lua_pop(L, 1);
}

extern const Module DISPLAY_MODULES[];
const Module DISPLAY_MODULES[] = {
    {"display", openDisplay},
    {"controller", openController},
    {"image", openImage},
    {nullptr, nullptr},
};

} // namespace luart
