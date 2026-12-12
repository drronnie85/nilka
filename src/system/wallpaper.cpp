#include "wallpaper.h"

#include <nilka.h>

#include <atomic>
#include <memory>
#include <string.h>
#include <vector>

#include "system/imagecodec.h"
#include "system/lua/runtime.h"
#include "system/shell/shell.h"
#include "system/screen.h"
#include "system/statusbar.h"
#include "system/ui.h"
#include "system/widgets/menu.h"

#include "src/libs/gif/lv_gif_private.h"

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
lv_obj_t* gifObj = nullptr; // прихований lv_gif — декодує кадри; показують view
uint8_t* gifData = nullptr;
lv_image_dsc_t gifDsc{};
uint32_t gifLast = 0;
std::shared_ptr<DecodeJob> job;
std::shared_ptr<LuaJob> lua;
lv_timer_t* timer = nullptr; // очікування декодування / кадри GIF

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
};

bool luaFrame(const std::shared_ptr<LuaJob>& j, void* frame, const int32_t* area);

void luaTask(void* arg) {
    std::unique_ptr<LuaStart> st(static_cast<LuaStart*>(arg));
    LogOutput out;
    luart::Context ctx;
    ctx.out = &out;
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

// Область шпалер — область вмісту звичайного екрана (прямокутний — без смужки статусбару)
void areaSize(int& w, int& h) {
    const Screen& sc = screen();
    w = sc.w;
    h = sc.h - (sc.round ? 0 : statusbar::HEIGHT);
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
    if (gifObj) {
        lv_obj_delete(gifObj);
        gifObj = nullptr;
    }
    if (buf) {
        lv_draw_buf_destroy(buf);
        buf = nullptr;
    }
    os::reallocLarge(gifData, 0);
    gifData = nullptr;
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

// Новий кадр GIF (lv_gif прихований — сам нічого не перемальовує)
void onGifTimer(lv_timer_t*) {
    if (!gifObj)
        return;
    auto* g = reinterpret_cast<lv_gif_t*>(gifObj);
    if (g->last_call == gifLast)
        return;
    gifLast = g->last_call;
    lv_image_cache_drop(src);
    invalidateActive();
}

void showGif(const std::string& p, int w, int h) {
    size_t n = 0;
    gifData = image::readFile(p, n);
    if (!gifData)
        return;
    gifDsc = {};
    gifDsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    gifDsc.header.cf = LV_COLOR_FORMAT_RAW;
    gifDsc.data = gifData;
    gifDsc.data_size = uint32_t(n);
    gifObj = lv_gif_create(lv_layer_bottom());
    lv_obj_add_flag(gifObj, LV_OBJ_FLAG_HIDDEN);
    lv_gif_set_src(gifObj, &gifDsc);
    const int32_t gw = lv_image_get_src_width(gifObj), gh = lv_image_get_src_height(gifObj);
    if (gw <= 0 || gh <= 0)
        return;
    uint32_t sx = 256, sy = 256;
    const Fit f = fit();
    if (f == Fit::Stretch) {
        sx = uint32_t(w * 256 / gw);
        sy = uint32_t(h * 256 / gh);
    } else if (f == Fit::Fit || f == Fit::Fill) {
        const bool wider = int64_t(w) * gh < int64_t(h) * gw;
        const bool byWidth = f == Fit::Fit ? wider : !wider;
        sx = sy = uint32_t(byWidth ? w * 256 / gw : h * 256 / gh);
    }
    // Center і Tile (GIF не мостимо) — 1:1, по центру
    setSource(lv_image_get_src(gifObj), sx, sy);
    timer = lv_timer_create(onGifTimer, 20, nullptr);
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
        bool fresh = false;
        if (src != frame) {
            setSource(frame);
            fresh = true; // нове джерело — перемалювати все засобами LVGL
        }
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

void applyLayer() {
    lv_obj_t* l = lv_layer_bottom();
    if (curMode == Mode::None) {
        lv_obj_set_style_bg_opa(l, LV_OPA_TRANSP, 0);
    } else {
        lv_obj_set_style_bg_color(l, lv_color_hex(color()), 0);
        lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    }
}

} // namespace

const char* const IMAGE_EXTS[] = {"bmp", "png", "jpg", "jpeg", "gif", nullptr};

Mode mode() {
    return Mode(prefs::getInt(NS, "mode", int(Mode::None)));
}

Fit fit() {
    return Fit(prefs::getInt(NS, "fit", int(Fit::Fill)));
}

uint32_t color() {
    return uint32_t(prefs::getInt(NS, "color", 0x203040));
}

std::string imagePath() {
    return prefs::getString(NS, "image", "");
}

std::string scriptPath() {
    return prefs::getString(NS, "script", "");
}

void setMode(Mode m) {
    prefs::putInt(NS, "mode", int(m));
}

void setFit(Fit f) {
    prefs::putInt(NS, "fit", int(f));
}

void setColor(uint32_t rgb) {
    prefs::putInt(NS, "color", int(rgb & 0xFFFFFF));
}

void setImage(const std::string& p) {
    prefs::putString(NS, "image", p);
    setMode(Mode::Image);
}

void setScript(const std::string& p) {
    prefs::putString(NS, "script", p);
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

void attach(lv_obj_t* scr) {
    screens.push_back(scr);
    lv_obj_add_event_cb(scr, onScreenDeleted, LV_EVENT_DELETE, nullptr);
    applyBg(scr);
}

bool active() {
    return curMode != Mode::None;
}

bool animated() {
    return curMode != Mode::Lua;
}

void apply() {
    clear();
    curMode = mode();
    applyLayer();
    Menu::setBackdrops(curMode != Mode::None); // на картинці білий текст пунктів інакше може не читатись
    Menu::setAnimations(curMode != Mode::Lua); // під Lua-шпалерами нерухоме меню передається знімком (ui::pushWallpaper)
    for (lv_obj_t* scr : screens)
        applyBg(scr);
    const Mode m = curMode;
    if (m == Mode::None || m == Mode::Color)
        return;
    int w, h;
    areaSize(w, h);
    const std::string p = m == Mode::Lua ? scriptPath() : imagePath();
    if (p.empty())
        return;
    if (m == Mode::Lua) {
        lua = std::make_shared<LuaJob>();
        os::startTask("wallpaper", luaTask, new LuaStart{lua, p}, 24 * 1024, 1, 0, true); // стек у PSRAM
        return;
    }
    if (image::isGifPath(p)) {
        showGif(p, w, h);
        return;
    }
    job = std::make_shared<DecodeJob>();
    job->path = p;
    job->fit = fit();
    job->w = w;
    job->h = h;
    job->bg = lv_color_to_u16(lv_color_hex(color()));
    os::startTask("wallpaper", decodeTask, new std::shared_ptr<DecodeJob>(job), 8192, 1, 0);
    timer = lv_timer_create(onDecodeTimer, 100, nullptr);
}

} // namespace wallpaper
} // namespace ui
