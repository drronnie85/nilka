#include "wallpaper.h"

#include <nilka.h>

#include <atomic>
#include <memory>
#include <string.h>
#include <vector>

#include "system/imagecodec.h"
#include "system/lua/runtime.h"
#include "system/users.h"
#include "system/shell/shell.h"
#include "system/screen.h"
#include "system/statusbar.h"
#include "system/ui.h"
#include "system/widgets/menu.h"

#include "src/display/lv_display_private.h"
#include "src/libs/gif/gifdec.h"

namespace ui {
namespace wallpaper {

namespace {

namespace os = nilka::os;
namespace prefs = nilka::prefs;

constexpr const char* NS = "wallpaper";

// Декодоване зображення під розмір екрана (RGB565, як LV_COLOR_FORMAT_RGB565)
struct DecodeJob {
    std::string path;
    Fit fit = Fit::Fill;
    int w = 0, h = 0; // розмір області шпалер
    uint16_t bg = 0;
    uint16_t* px = nullptr;
    std::vector<int> mapX, mapY; // піксель екрана -> піксель джерела (-1 — тло)
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    bool ok = false;
    ~DecodeJob() {
        os::reallocLarge(px, 0);
    }
};

struct LuaJob {
    std::atomic<bool> stop{false};
};

// Звичайні екрани (прозорі, коли шпалери є); саме зображення — одне, на lv_layer_bottom
std::vector<lv_obj_t*> screens;
lv_obj_t* view = nullptr;
const void* src = nullptr;
Mode curMode = Mode::None; // з apply() — щоб не читати NVS на кожну анімацію // lv_draw_buf_t* (зображення, кадр Lua) або lv_image_dsc_t* (кадр GIF)
uint32_t scaleX = 256, scaleY = 256;
lv_draw_buf_t* buf = nullptr; // декодоване зображення
std::shared_ptr<DecodeJob> job;
std::shared_ptr<LuaJob> lua;
std::string over; // заставка (setOverride)
lv_timer_t* timer = nullptr; // очікування декодування

// Відображення однієї осі: d (0..dst-1) -> s (0..src-1) або -1
void buildMap(std::vector<int>& m, int dst, int src, Fit fit, int64_t num, int64_t den) {
    m.assign(size_t(dst), -1);
    if (fit == Fit::Tile) {
        for (int d = 0; d < dst; d++)
            m[size_t(d)] = d % src;
        return;
    }
    if (fit == Fit::Stretch) {
        for (int d = 0; d < dst; d++)
            m[size_t(d)] = int(int64_t(d) * src / dst);
        return;
    }
    // Center (num = den = 1), Fit/Fill — масштаб num/den, по центру
    const int64_t scaled = int64_t(src) * num / den;
    const int64_t off = (int64_t(dst) - scaled) / 2;
    for (int d = 0; d < dst; d++) {
        const int64_t s = (int64_t(d) - off) * den / num;
        if (d - off >= 0 && s >= 0 && s < src)
            m[size_t(d)] = int(s);
    }
}

struct WallSink : image::Sink {
    DecodeJob* j;
    explicit WallSink(DecodeJob* j) : j(j) {
    }
    bool begin(int sw, int sh) override {
        int64_t num = 1, den = 1;
        if (j->fit == Fit::Fit || j->fit == Fit::Fill) {
            // масштаб = w/sw або h/sh: менший (вписати) чи більший (заповнити)
            const bool wider = int64_t(j->w) * sh < int64_t(j->h) * sw; // джерело ширше за екран
            const bool byWidth = j->fit == Fit::Fit ? wider : !wider;
            num = byWidth ? j->w : j->h;
            den = byWidth ? sw : sh;
        }
        buildMap(j->mapX, j->w, sw, j->fit, num, den);
        buildMap(j->mapY, j->h, sh, j->fit, num, den);
        j->px = static_cast<uint16_t*>(os::reallocLarge(nullptr, size_t(j->w) * j->h * 2));
        if (!j->px)
            return false;
        for (size_t i = 0; i < size_t(j->w) * j->h; i++)
            j->px[i] = j->bg;
        return !j->cancel;
    }
    void block(int x0, int y0, int bw, int bh, const uint8_t* rgba) override {
        if (j->cancel)
            return;
        for (int dy = 0; dy < j->h; dy++) {
            const int sy = j->mapY[size_t(dy)] - y0;
            if (sy < 0 || sy >= bh)
                continue;
            uint16_t* out = j->px + size_t(dy) * j->w;
            for (int dx = 0; dx < j->w; dx++) {
                const int sx = j->mapX[size_t(dx)] - x0;
                if (sx < 0 || sx >= bw)
                    continue;
                const uint8_t* p = rgba + (size_t(sy) * bw + sx) * 4;
                const uint32_t a = p[3];
                if (a == 0)
                    continue;
                out[dx] = lv_color_to_u16(lv_color_make(uint8_t(p[0] * a / 255), uint8_t(p[1] * a / 255), uint8_t(p[2] * a / 255)));
            }
        }
    }
};

void decodeTask(void* arg) {
    auto* holder = static_cast<std::shared_ptr<DecodeJob>*>(arg);
    std::shared_ptr<DecodeJob> j = *holder;
    delete holder;
    size_t n = 0;
    uint8_t* d = image::readFile(j->path, n);
    if (d && !j->cancel) {
        WallSink sink(j.get());
        const std::string err = image::decode(d, n, sink);
        j->ok = j->px != nullptr;
        if (!err.empty())
            os::log("[wallpaper] %s: %s\n", j->path.c_str(), err.c_str());
    }
    os::reallocLarge(d, 0);
    j->done = true;
}

// print скрипта шпалер — у лог
class LogOutput : public shell::Output {
public:
    void write(const char* s, size_t n) override {
        for (size_t i = 0; i < n; i++) {
            if (s[i] == '\n') {
                os::log("[wallpaper] %s\n", line.c_str());
                line.clear();
            } else {
                line += s[i];
            }
        }
    }

private:
    std::string line;
};

struct LuaStart {
    std::shared_ptr<LuaJob> job;
    std::string path;
    bool full; // заставка — на весь екран
};

bool luaFrame(const std::shared_ptr<LuaJob>& j, void* frame, const int32_t* area);

// Іде анімація зміни екрана (lv_screen_load_anim)
bool transitioning() {
    const lv_display_t* d = lv_display_get_default();
    return d && (d->prev_scr || d->scr_to_load);
}

void luaTask(void* arg) {
    std::unique_ptr<LuaStart> st(static_cast<LuaStart*>(arg));
    users::becomeSession(); // скрипт шпалер — від імені того, хто в інтерфейсі
    LogOutput out;
    luart::Context ctx;
    ctx.out = &out;
    ctx.gui = true;
    ctx.wallpaperFull = st->full;
    ctx.cwd = nilka::fs::parent(st->path);
    std::shared_ptr<LuaJob> job = st->job;
    ctx.wallpaper = [job](void* frame, const int32_t* area) {
        return luaFrame(job, frame, area);
    };
    LuaJob* j = st->job.get();
    ctx.aborted = [j] {
        return j->stop.load();
    };
    if (lua_State* L = luart::open(&ctx)) {
        luart::runFile(L, st->path);
        luart::close(L);
    }
}

// Область шпалер — область вмісту звичайного екрана (прямокутний — без смужки статусбару); заставка — увесь екран
void areaSize(int& w, int& h) {
    const Screen& sc = screen();
    w = sc.w;
    h = sc.h - (sc.round || !over.empty() ? 0 : statusbar::HEIGHT);
}

void refreshView() {
    if (!src) {
        if (view) {
            lv_obj_delete(view);
            view = nullptr;
        }
        return;
    }
    if (!view) {
        int w, h;
        areaSize(w, h);
        view = lv_image_create(lv_layer_bottom());
        lv_obj_remove_flag(view, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(view, w, h);
        lv_obj_set_pos(view, 0, screen().h - h); // прямокутний — під смужкою статусбару
        lv_image_set_inner_align(view, LV_IMAGE_ALIGN_CENTER);
    }
    lv_image_set_src(view, src);
    lv_image_set_scale_x(view, scaleX);
    lv_image_set_scale_y(view, scaleY);
}

void setSource(const void* s, uint32_t sx = 256, uint32_t sy = 256) {
    src = s;
    scaleX = sx;
    scaleY = sy;
    refreshView();
}

// Шпалери зараз видно (активний — звичайний екран): перемалювати; false — не видно
// area — {x1, y1, x2, y2} у координатах кадру Lua (розмір кадру = розмір view); nullptr — увесь view
bool invalidateActive(const int32_t* area = nullptr, bool invalidate = true) {
    lv_obj_t* act = lv_screen_active();
    for (lv_obj_t* scr : screens)
        if (scr == act) {
            if (view && invalidate) {
                if (area) {
                    lv_area_t c;
                    lv_obj_get_coords(view, &c);
                    const lv_area_t a = {c.x1 + area[0], c.y1 + area[1], c.x1 + area[2], c.y1 + area[3]};
                    lv_obj_invalidate_area(lv_layer_bottom(), &a);
                } else {
                    lv_obj_invalidate(view);
                }
            }
            return true;
        }
    return false;
}

void clear() {
    setSource(nullptr);
    if (job) {
        job->cancel = true;
        job.reset();
    }
    if (lua) {
        lua->stop = true; // скрипт сам звільнить полотно (__gc), до екранів воно вже не прив'язане
        lua.reset();
    }
    if (timer) {
        lv_timer_delete(timer);
        timer = nullptr;
    }
    if (buf) {
        lv_draw_buf_destroy(buf);
        buf = nullptr;
    }
}

void onDecodeTimer(lv_timer_t*) {
    std::shared_ptr<DecodeJob> j = job;
    if (!j || !j->done)
        return;
    lv_timer_delete(timer);
    timer = nullptr;
    job.reset();
    if (!j->ok)
        return;
    buf = lv_draw_buf_create(uint32_t(j->w), uint32_t(j->h), LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    if (!buf)
        return;
    for (int y = 0; y < j->h; y++)
        memcpy(static_cast<uint8_t*>(buf->data) + size_t(y) * buf->header.stride, j->px + size_t(y) * j->w, size_t(j->w) * 2);
    setSource(buf);
}

// Кадр Lua-полотна (під ui::Lock, з таску скрипта)
// Кадр Lua-полотна (з таску скрипта, без Lock): поки меню нерухоме — напряму (ui::pushWallpaper), інакше — LVGL
bool luaFrame(const std::shared_ptr<LuaJob>& j, void* frame, const int32_t* area) {
    lv_obj_t* v = nullptr;
    lv_area_t a;
    {
        Lock lock;
        if (j != lua)
            return true; // застарілий скрипт — його вже зупинили
        if (!frame) {
            setSource(nullptr);
            return true;
        }
        if (!screenPowered())
            return false; // екран вимкнено — скрипт чекає
        bool fresh = false;
        if (src != frame) {
            setSource(frame);
            fresh = true; // нове джерело — перемалювати все засобами LVGL
        }
        // Поки їде анімація (карусель меню, перехід між екранами) — кадр не беремо: інакше кожен кадр шпалер змушує
        // LVGL складати весь екран заново і на анімацію лишається 2 кадри замість 4. Скрипт/GIF чекає (~0.2 с).
        if (Menu::animating() || transitioning())
            return false;
        lv_image_cache_drop(frame);
        if (!fresh && view && scaleX == 256 && scaleY == 256) {
            if (!invalidateActive(nullptr, false))
                return false; // шпалер не видно — скрипт чекає
            v = view;
            a = area ? lv_area_t{area[0], area[1], area[2], area[3]} : lv_area_t{0, 0, lv_obj_get_width(view) - 1, lv_obj_get_height(view) - 1};
        } else {
            OwnInvalidation own;
            return invalidateActive(fresh ? nullptr : area);
        }
    }
    if (pushWallpaper(v, static_cast<lv_draw_buf_t*>(frame)->data, a))
        return true;
    Lock lock;
    if (j != lua)
        return true;
    OwnInvalidation own;
    invalidateActive(area);
    return true;
}

void onScreenDeleted(lv_event_t* e) {
    lv_obj_t* scr = static_cast<lv_obj_t*>(lv_event_get_target(e));
    for (size_t i = 0; i < screens.size(); i++)
        if (screens[i] == scr) {
            screens.erase(screens.begin() + long(i));
            break;
        }
}

// Шпалери є — екран прозорий (під ним нижній шар: колір + зображення); нема — тло теми
void applyBg(lv_obj_t* scr) {
    if (curMode == Mode::None)
        lv_obj_remove_local_style_prop(scr, LV_STYLE_BG_OPA, 0);
    else
        lv_obj_set_style_bg_opa(scr, LV_OPA_TRANSP, 0);
}

uint32_t backColor() {
    return over.empty() ? color() : 0;
}

void applyLayer() {
    lv_obj_t* l = lv_layer_bottom();
    if (curMode == Mode::None) {
        lv_obj_set_style_bg_opa(l, LV_OPA_TRANSP, 0);
    } else {
        lv_obj_set_style_bg_color(l, lv_color_hex(backColor()), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    }
}

} // namespace

const char* const IMAGE_EXTS[] = {"bmp", "png", "jpg", "jpeg", "gif", nullptr};

Mode mode() {
    if (NILKA_LITE)
        return Mode::None;
    return Mode(users::prefInt(NS, "mode", int(Mode::None)));
}

Fit fit() {
    return Fit(users::prefInt(NS, "fit", int(Fit::Fill)));
}

uint32_t color() {
    return uint32_t(users::prefInt(NS, "color", 0x203040));
}

std::string imagePath() {
    return users::prefString(NS, "image", "");
}

std::string scriptPath() {
    return users::prefString(NS, "script", "");
}

void setMode(Mode m) {
    users::putPrefInt(NS, "mode", int(m));
}

void setFit(Fit f) {
    users::putPrefInt(NS, "fit", int(f));
}

void setColor(uint32_t rgb) {
    users::putPrefInt(NS, "color", int(rgb & 0xFFFFFF));
}

void setImage(const std::string& p) {
    users::putPrefString(NS, "image", p);
    setMode(Mode::Image);
}

void setScript(const std::string& p) {
    users::putPrefString(NS, "script", p);
    setMode(Mode::Lua);
}

const char* modeName(Mode m) {
    switch (m) {
    case Mode::Color:
        return "color";
    case Mode::Image:
        return "image";
    case Mode::Lua:
        return "script";
    default:
        return "none";
    }
}

const char* fitName(Fit f) {
    switch (f) {
    case Fit::Center:
        return "center";
    case Fit::Tile:
        return "tile";
    case Fit::Stretch:
        return "stretch";
    case Fit::Fit:
        return "fit";
    default:
        return "fill";
    }
}

// GIF: власний таск декодує кадри (gifdec LVGL), масштабує під екран у RGB565_SWAPPED і віддає тим самим шляхом,
// що й кадр Lua (luaFrame -> pushWallpaper: кадр напряму, нерухоме меню — знімком). Через LVGL (lv_gif + lv_image
// на lv_layer_bottom) кожен кадр перемальовував увесь екран з PSRAM — гальмували і меню, і анімації.
struct GifStart {
    std::shared_ptr<LuaJob> job;
    std::string path;
    Fit fit;
    int w, h;
    uint16_t bg; // RGB565_SWAPPED
};

inline uint16_t swapped565(uint8_t r, uint8_t g, uint8_t b) {
    const uint16_t v = uint16_t(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    return uint16_t((v >> 8) | (v << 8));
}

void gifTask(void* arg) {
    std::unique_ptr<GifStart> st(static_cast<GifStart*>(arg));
    const std::shared_ptr<LuaJob> job = st->job;
    const int w = st->w, h = st->h;
    size_t n = 0;
    uint8_t* data = image::readFile(st->path, n);
    gd_GIF* gif = data ? gd_open_gif_data(data) : nullptr;
    const size_t bytes = size_t(w) * h * 2;
    uint8_t* canvas = gif ? static_cast<uint8_t*>(os::reallocLarge(nullptr, size_t(gif->width) * gif->height * 4)) : nullptr;
    uint16_t* mem[2] = {static_cast<uint16_t*>(os::allocFrame(bytes)), static_cast<uint16_t*>(os::allocFrame(bytes))};
    lv_draw_buf_t frame{};
    if (gif && canvas && mem[0] && mem[1]) {
        const int gw = gif->width, gh = gif->height;
        int64_t num = 1, den = 1;
        Fit fit = st->fit == Fit::Tile ? Fit::Center : st->fit; // GIF не мостимо
        if (fit == Fit::Fit || fit == Fit::Fill) {
            const bool wider = int64_t(w) * gh < int64_t(h) * gw;
            const bool byWidth = fit == Fit::Fit ? wider : !wider;
            num = byWidth ? w : h;
            den = byWidth ? gw : gh;
        }
        std::vector<int> mapX, mapY;
        buildMap(mapX, w, gw, fit, num, den);
        buildMap(mapY, h, gh, fit, num, den);
        memset(canvas, 0, size_t(gw) * gh * 4);
        lv_draw_buf_init(&frame, uint32_t(w), uint32_t(h), LV_COLOR_FORMAT_RGB565_SWAPPED, uint32_t(w) * 2, mem[0], bytes);
        int back = 1;
        uint32_t due = os::millis();
        while (!job->stop) {
            if (gd_get_frame(gif) <= 0) { // кінець (останній повтор) або помилка — по колу
                gd_rewind(gif);
                if (gd_get_frame(gif) <= 0)
                    break;
            }
            gd_render_frame(gif, canvas);
            const uint32_t delay = LV_MAX(uint32_t(gif->gce.delay) * 10, 20u);
            // Кадр під екран: найближчий піксель, поза зображенням — тло
            uint16_t* out = mem[back];
            for (int y = 0; y < h; y++) {
                const int sy = mapY[size_t(y)];
                uint16_t* row = out + size_t(y) * w;
                if (sy < 0) {
                    for (int x = 0; x < w; x++)
                        row[x] = st->bg;
                    continue;
                }
                const uint8_t* src = canvas + size_t(sy) * gw * 4;
                for (int x = 0; x < w; x++) {
                    const int sx = mapX[size_t(x)];
                    if (sx < 0) {
                        row[x] = st->bg;
                        continue;
                    }
                    const uint8_t* p = src + size_t(sx) * 4; // B G R A
                    row[x] = p[3] ? swapped565(p[2], p[1], p[0]) : st->bg;
                }
            }
            {
                Lock lock;
                frame.data = reinterpret_cast<uint8_t*>(out); // задній стає видимим; LVGL бачить лише frame.data
                frame.unaligned_data = frame.data;
            }
            back ^= 1;
            due += delay;
            const int32_t wait = int32_t(due - os::millis());
            if (wait > 0)
                os::sleepMs(uint32_t(wait));
            else if (wait < -200)
                due = os::millis(); // відстали (екран перекрито, повільний кадр) — без надолужування
            while (!job->stop && !luaFrame(job, &frame, nullptr))
                os::sleepMs(100); // шпалер не видно (відкрито fullscreen) — чекати
        }
    } else {
        os::log("[wallpaper] gif: can't open %s\n", st->path.c_str());
    }
    {
        Lock lock;
        if (src == &frame)
            setSource(nullptr);
    }
    if (gif)
        gd_close_gif(gif);
    os::reallocLarge(canvas, 0);
    os::reallocLarge(data, 0);
    os::freeFrame(mem[0]);
    os::freeFrame(mem[1]);
}

void attach(lv_obj_t* scr) {
    screens.push_back(scr);
    lv_obj_add_event_cb(scr, onScreenDeleted, LV_EVENT_DELETE, nullptr);
    applyBg(scr);
}

bool active() {
    return curMode != Mode::None;
}

void setOverride(const std::string& path) {
    if (NILKA_LITE)
        return;
    if (path == over)
        return;
    const std::string was = over;
    over = path;
    // Той самий скрипт уже йде шпалерами, а область однакова (круглий екран) — хай іде далі без перезапуску
    if (screen().round && mode() == Mode::Lua && scriptPath() == (path.empty() ? was : path) && lua) {
        applyLayer();
        return;
    }
    apply();
}

void apply() {
    clear();
    const bool saver = !over.empty();
    const bool script = saver && over.size() > 4 && over.compare(over.size() - 4, 4, ".lua") == 0;
    curMode = saver ? (script ? Mode::Lua : Mode::Image) : mode();
    applyLayer();
    const os::NoAppTag clean; // шпалери — справа ОС, навіть якщо змінив їх застосунок (скрипт шпалер має свою мітку)
    for (lv_obj_t* scr : screens)
        applyBg(scr);
    const Mode m = curMode;
    if (m == Mode::None || m == Mode::Color)
        return;
    int w, h;
    areaSize(w, h);
    const std::string p = saver ? over : m == Mode::Lua ? scriptPath() : imagePath();
    const Fit how = saver ? Fit::Fill : fit();
    if (p.empty())
        return;
    if (m == Mode::Lua) {
        lua = std::make_shared<LuaJob>();
        os::startTask("wallpaper", luaTask, new LuaStart{lua, p, saver}, 24 * 1024, 1, 0, true); // стек у PSRAM
        return;
    }
    if (image::isGifPath(p)) {
        lua = std::make_shared<LuaJob>(); // той самий шлях кадрів, що в Lua (luaFrame)
        const uint16_t bg = lv_color_to_u16(lv_color_hex(backColor()));
        os::startTask("wallpaper", gifTask, new GifStart{lua, p, how, w, h, uint16_t((bg >> 8) | (bg << 8))}, 16 * 1024, 1,
                      0, true); // стек у PSRAM (файл — через fs); 16 КБ — luaFrame рендерить накладку екрана LVGL (-O2: 6 КБ переповнювались)
        return;
    }
    job = std::make_shared<DecodeJob>();
    job->path = p;
    job->fit = how;
    job->w = w;
    job->h = h;
    job->bg = lv_color_to_u16(lv_color_hex(backColor()));
    os::startTask("wallpaper", decodeTask, new std::shared_ptr<DecodeJob>(job), 8192, 1, 0);
    timer = lv_timer_create(onDecodeTimer, 100, nullptr);
}

} // namespace wallpaper
} // namespace ui
