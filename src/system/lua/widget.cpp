#include "widget.h"

#include <string.h>

#include <algorithm>
#include <map>

#include <lua.hpp>
#include <nilka.h>

#include "system/procs.h"
#include "system/shell/shell.h"
#include "system/users.h"

namespace os = nilka::os;
namespace fs = nilka::fs;

namespace luart {

namespace {

constexpr uint32_t INIT_LIMIT_MS = 5000, FRAME_LIMIT_MS = 3000; // render чекає ui::Lock — LVGL тримає його весь рендер
constexpr uint32_t RETRY_MS = 30000;

ConfigValues configOf(const std::string& path) {
    Manifest m;
    readManifest(path, m);
    return loadConfig(m);
}

} // namespace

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

std::vector<WidgetInfo> listWidgets(const std::string& kind) {
    std::map<std::string, WidgetInfo> byId; // пізніша папка перекриває: свій > пакет > вбудований
    users::User u;
    const std::string home = users::find(users::session(), u) ? u.home : std::string();
    const std::string dirs[] = {"/rom/share/" + kind, std::string(fs::USR) + "/share/" + kind,
                                home.empty() ? "" : home + "/.local/share/" + kind};
    const std::string type = kind == APPLETS ? "applet" : "desklet"; // каталог показує лише свій @type
    auto strip = [](std::string n, const char* ext) {
        const size_t k = strlen(ext);
        return n.size() > k && n.compare(n.size() - k, k, ext) == 0 ? n.substr(0, n.size() - k) : n;
    };
    for (const std::string& dir : dirs) {
        std::vector<fs::Entry> list;
        if (dir.empty() || !fs::list(dir, list))
            continue;
        for (const fs::Entry& e : list) {
            std::string path, id;
            if (e.name[0] == '.') {
                continue;
            } else if (e.dir) { // віджет-папка: NAME/NAME.lua
                id = e.name;
                path = dir + "/" + e.name + "/" + e.name + ".lua";
            } else if (fs::isLink(dir + "/" + e.name)) { // ярлик на віджет деінде (поруч із застосунком пакета)
                id = strip(strip(e.name, ".link"), ".lua");
                path = fs::readLink(dir + "/" + e.name); // відносний — уже від папки ярлика
            } else if (strip(e.name, ".lua") != e.name) {
                id = strip(e.name, ".lua");
                path = dir + "/" + e.name;
            } else {
                continue;
            }
            fs::Entry st;
            if (path.empty() || !fs::stat(path, st) || st.dir)
                continue;
            Manifest m;
            readManifest(path, m);
            if (m.type != type)
                continue;
            byId[id] = {id, path, m.title(), m.icon, m.desc};
        }
    }
    std::vector<WidgetInfo> out;
    for (auto& kv : byId)
        out.push_back(kv.second);
    std::sort(out.begin(), out.end(), [](const WidgetInfo& a, const WidgetInfo& b) { return a.name < b.name; });
    return out;
}

// Вивід — у журнал; застарілого хоста — ні: «interrupted» там нормальне завершення
class Widget::Log : public shell::Output {
public:
    explicit Log(const Spec& s) : s(s) {
    }
    void write(const char* p, size_t n) override {
        if (s.stale())
            return;
        for (size_t i = 0; i < n; i++) {
            if (p[i] == '\n') {
                os::log("[%s] %s: %s\n", s.tag.c_str(), s.id.c_str(), line.c_str());
                line.clear();
            } else {
                line += p[i];
            }
        }
    }

private:
    const Spec& s;
    std::string line;
};

// Усе — з таску хоста; current — чий код виконується: йому вивід, ліміт часу й кадри
class Widget::Pool : public shell::Output {
public:
    explicit Pool(std::string tag) : tag(std::move(tag)) {
    }
    ~Pool() override {
        close(L);
    }
    void write(const char* p, size_t n) override {
        if (current)
            current->out->write(p, n);
    }
    lua_State* acquire(const Widget& w) {
        if (!L) {
            ctx = std::make_unique<Context>();
            ctx->out = this;
            ctx->cwd = "/";
            ctx->widgetW = w.s.w;
            ctx->widgetH = w.s.h;
            ctx->aborted = [this] { return current && current->expired(); };
            ctx->widget = [this](const void* buf) {
                if (current)
                    current->drawn(buf);
            };
            L = open(ctx.get());
            if (!L)
                return nullptr;
            procs::rename(ctx->pid, "lua (" + tag + ")");
        } else if (ctx->killed) {
            return nullptr; // kill: решта віджетів ще відпустить стан, тоді — новий
        }
        users++;
        return L;
    }
    void release() {
        if (--users == 0) {
            close(L);
            L = nullptr;
        }
    }
    void enter(Widget* w) {
        current = w;
        if (w)
            ctx->abortThrown = 0;
    }

private:
    std::string tag;
    std::unique_ptr<Context> ctx;
    lua_State* L = nullptr;
    int users = 0;
    Widget* current = nullptr;
};

std::shared_ptr<Widget::Pool> Widget::makePool(const std::string& tag) {
    return std::make_shared<Pool>(tag);
}

Widget::Widget(Spec spec) : s(std::move(spec)) {
}

Widget::~Widget() {
    stop();
}

void Widget::stop() {
    if (L && row && !s.stale())
        limited(FRAME_LIMIT_MS, [this] { return slot >= 0 ? sharedCall(L, slot, s.path, "row_done") : rowCall(L, "row_done"); });
    if (L && slot >= 0) {
        s.pool->enter(this);
        sharedClose(L, slot); // полотно ховає кадр
        s.pool->enter(nullptr);
        s.pool->release();
    } else if (L) {
        close(L); // полотно (__gc) ховає кадр
    }
    L = nullptr;
}

bool Widget::expired() const {
    const uint32_t b = busy.load();
    // Різниця — знакова: busy = millis() | 1 може бути на 1 мс попереду
    return s.stale() || (b && int32_t(os::millis() - b) > int32_t(limit.load()));
}

void Widget::drawn(const void* buf) { // під ui::Lock (render / закриття полотна)
    if (!s.stale())
        s.frame(buf);
}

bool Widget::limited(uint32_t ms, const std::function<bool()>& fn) {
    const uint32_t t = os::millis();
    limit = ms;
    busy = t | 1;
    if (slot >= 0)
        s.pool->enter(this);
    const bool ok = fn();
    if (slot >= 0)
        s.pool->enter(nullptr);
    const uint32_t spent = os::millis() - t;
    busy = 0;
    if (!ok && spent >= ms && !s.stale())
        os::log("[%s] %s: took longer than %u ms, stopped\n", s.tag.c_str(), s.id.c_str(), unsigned(ms));
    return ok;
}

void Widget::start() {
    stop();
    fail = false;
    out = std::make_unique<Log>(s);
    cfg = configOf(s.path);
    first = true;
    due = os::millis();
    if (startShared())
        return;
    ctx = std::make_unique<Context>();
    ctx->out = out.get();
    ctx->cwd = fs::parent(s.path);
    ctx->aborted = [this] { return expired(); };
    ctx->widget = [this](const void* buf) { drawn(buf); };
    ctx->widgetW = s.w;
    ctx->widgetH = s.h;
    L = open(ctx.get());
    if (L) {
        runString(L, "nilka.fps = 1", "=widget");
        if (limited(INIT_LIMIT_MS, [this] { return runFile(L, s.path); })) {
            row = isRow(L);
            if (!row && s.row)
                s.row(nullptr);
            return;
        }
    }
    stop();
    fail = true;
    retryAt = os::millis() + RETRY_MS;
}

bool Widget::startShared() {
    if (!s.pool || s.path.compare(0, 11, "/rom/share/") != 0 || s.path.find("..") != std::string::npos)
        return false;
    row = false; // міг лишитись від попереднього запуску: stop() кликав би row_done у порожній комірці
    L = s.pool->acquire(*this);
    if (L) {
        slot = 0; // limited: виклик у спільному стані
        bool ok = limited(INIT_LIMIT_MS, [this] {
            int id = -1;
            const bool ok = sharedOpen(L, s.path, id);
            slot = id;
            return ok;
        });
        row = ok && sharedIsRow(L, slot);
        if (ok) {
            if (!row && s.row)
                s.row(nullptr);
            return true;
        }
    }
    row = false;
    stop();
    fail = true;
    retryAt = os::millis() + RETRY_MS;
    return true;
}

uint32_t Widget::step() {
    uint32_t now = os::millis();
    if (!L) {
        if (!fail || int32_t(now - retryAt) < 0)
            return fail ? retryAt - now : RETRY_MS;
        start();
        if (!L)
            return RETRY_MS;
        now = os::millis();
    }
    if (int32_t(now - due) < 0)
        return due - now;
    uint32_t period = 1000;
    RowState st;
    const uint32_t dt = first ? 0 : now - last;
    const bool ok = limited(first ? INIT_LIMIT_MS : FRAME_LIMIT_MS, [&] {
        return slot >= 0 ? sharedFrame(L, slot, s.path, first, dt, period, st) : frame(L, first, dt, period);
    });
    first = false;
    last = now;
    due = now + period;
    if (ok && row && s.row && (slot >= 0 || rowState(L, st)))
        s.row(&st);
    if (!ok) {
        stop();
        fail = true;
        retryAt = os::millis() + RETRY_MS;
        return RETRY_MS;
    }
    const int32_t left = int32_t(due - os::millis());
    return left > 0 ? uint32_t(left) : 0;
}

void Widget::checkConfig() {
    if (configOf(s.path) != cfg)
        start();
}

void Widget::change(int v) {
    if (!L || !row)
        return;
    limited(FRAME_LIMIT_MS, [&] { return slot >= 0 ? sharedCall(L, slot, s.path, "row_change", &v) : rowCall(L, "row_change", &v); });
    due = os::millis();
}

void Widget::refresh() {
    if (row)
        due = os::millis();
}

bool Widget::tap() {
    if (!L)
        return false;
    bool has = false;
    if (slot >= 0) {
        limited(FRAME_LIMIT_MS, [&] { return sharedTap(L, slot, s.path, has); });
        if (has)
            due = os::millis();
        return has;
    }
    if (lua_getglobal(L, "nilka") == LUA_TTABLE) {
        lua_pushstring(L, "tap");
        has = lua_rawget(L, -2) == LUA_TFUNCTION;
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    if (has) {
        limited(FRAME_LIMIT_MS, [this] { return runString(L, "nilka.tap()", "=tap"); });
        due = os::millis(); // натискання могло щось змінити — одразу кадр
    }
    return has;
}

} // namespace luart
