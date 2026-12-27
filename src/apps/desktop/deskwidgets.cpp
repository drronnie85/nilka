#include "deskwidgets.h"

#include "system/memguard.h"

#include <string.h>

#include <algorithm>
#include <map>

#include "system/i18n.h"
#include "system/ui.h"
#include "system/users.h"

namespace os = nilka::os;

namespace deskwidgets {

namespace {
std::map<std::string, Known>& knownMap() {
    static std::map<std::string, Known> m;
    return m;
}
// Під ui::Lock
std::vector<Host*>& hosts() {
    static std::vector<Host*> v;
    return v;
}
int paused = 0;
int tasks = 0; // полегшена — лише один таск (стан Lua) на всі столи: тека, з якої йдемо, спершу віддає свій
} // namespace

void pause(bool on) {
#if NILKA_LITE
    Host::pauseAll(on);
#else
    (void)on;
#endif
}

void Host::pauseAll(bool on) {
    ui::Lock lock;
    paused = on ? paused + 1 : std::max(0, paused - 1);
    for (Host* h : hosts()) {
        if (!paused && h->active)
            h->touch();
        else
            h->wake.give();
    }
}

const Known* known(const std::string& path) {
    const auto it = knownMap().find(path);
    return it == knownMap().end() ? nullptr : &it->second;
}

void probe(const std::string& path) {
    bool got = false, row = false;
    luart::RowState st;
    {
        luart::Widget w(luart::Widget::Spec{"widgets", path, path, 1, 1, [] { return false; }, [](const void*) {},
                                            [&](const luart::RowState* s) {
                                                got = true;
                                                row = s != nullptr;
                                                if (s)
                                                    st = *s;
                                            }});
        w.start(); // полотно — одразу відомо (row(nullptr)); рядок — після першого кадру
        if (!got)
            w.step();
    }
    if (got)
        knownMap()[path] = Known{row, st, ui::language()};
}

Host::Host(int w, int h, Frame onFrame, NoTap onNoTap, Row onRow)
    : w(w), h(h), onFrame(std::move(onFrame)), onNoTap(std::move(onNoTap)), onRow(std::move(onRow)) {
    ui::Lock lock;
    hosts().push_back(this);
}

Host::~Host() {
    ui::Lock lock;
    hosts().erase(std::remove(hosts().begin(), hosts().end(), this), hosts().end());
    for (Picture& p : pictures)
        lv_draw_buf_destroy(p.buf);
}

void Host::start() {
    ui::Lock lock;
    ensureTask();
}

void Host::ensureTask() {
    if (running || quit || (NILKA_LITE && (paused || !(dirty || !changes.empty() || !later.empty()) || want.empty() || !active || !memguard::ready(memguard::Kind::Command))))
        return;
    const std::shared_ptr<Host> me = weak_from_this().lock();
    if (!me || (NILKA_LITE && tasks > 0))
        return;
    auto* self = new std::shared_ptr<Host>(me);
    running = true;
    tasks++;
    const bool ok = os::startTask("widgets", [](void* p) {
        std::shared_ptr<Host> h = std::move(*static_cast<std::shared_ptr<Host>*>(p));
        delete static_cast<std::shared_ptr<Host>*>(p);
        const bool fine = os::survive("widgets", [&] { h->run(); });
        ui::Lock lock;
        h->running = false;
        tasks--;
        if (NILKA_LITE) // стан Lua вже звільнено — черга наступного столу; кому забракло пам'яті — коли знову покажуть
            for (Host* o : std::vector<Host*>(hosts()))
                if (fine || o != h.get())
                    o->ensureTask();
    }, self, NILKA_STACK(24 * 1024, 12 * 1024), 1, -1, true);
    if (!ok) {
        delete self;
        running = false;
        tasks--;
    }
}

void Host::touch(bool all) {
    dirty = dirty || all;
    if (NILKA_LITE)
        ensureTask();
    wake.give();
}

void Host::detach() {
    quit = true;
    onFrame = nullptr;
    onNoTap = nullptr;
    onRow = nullptr;
    wake.give();
}

void Host::setActive(bool on) {
    if (on && !active)
        shown = true;
    active = on;
    touch();
}

void Host::restart() {
    restarts++;
    touch();
}

void Host::setWidgets(const std::vector<luart::WidgetInfo>& ws) {
    want = ws;
    for (auto it = pictures.begin(); it != pictures.end();) { // прибрані — віддати пам'ять (пунктів меню з ними вже немає)
        if (std::any_of(ws.begin(), ws.end(), [&](const luart::WidgetInfo& i) { return i.id == it->id; })) {
            ++it;
        } else {
            lv_draw_buf_destroy(it->buf);
            it = pictures.erase(it);
        }
    }
    serial++;
    touch();
}

void Host::tap(const std::string& id) {
    taps.push_back(id);
    touch(false);
}

void Host::refreshSoon(const std::string& id) {
    if (NILKA_LITE)
        return; // наш таск забрав би пам'ять саме в того, що запускається; перерахує pause(false), коли він скінчиться
    const uint32_t now = os::millis();
    for (uint32_t ms : {400u, 1500u, 4000u})
        later.emplace_back(id, now + ms);
    touch(false);
}

void Host::change(const std::string& id, int v) {
    changes.emplace_back(id, v);
    touch(false);
}

// З таску віджетів (без блокування)
void Host::rowState(const std::string& id, const std::string& path, const luart::RowState* st) {
    ui::Lock lock;
    Known& k = knownMap()[path];
    const bool was = k.row;
    k.lang = ui::language();
    if (!st) {
        k.row = false;
        if (was && onRow)
            onRow(id);
        return;
    }
    const bool same = was && k.st.same(*st);
    k.row = true;
    k.st = *st;
    if (!same && onRow && !quit)
        onRow(id);
}

const lv_draw_buf_t* Host::picture(const std::string& id) const {
    for (const Picture& p : pictures)
        if (p.id == id)
            return p.buf;
    return nullptr;
}

// Під ui::Lock
void Host::store(const std::string& id, const void* drawBuf) {
    if (!drawBuf || quit) // віджет зупинено — лишається останній кадр
        return;
    if (std::none_of(want.begin(), want.end(), [&](const luart::WidgetInfo& i) { return i.id == id; }))
        return;
    const auto* src = static_cast<const lv_draw_buf_t*>(drawBuf);
    lv_draw_buf_t* dst = const_cast<lv_draw_buf_t*>(picture(id));
    if (!dst) {
        dst = lv_draw_buf_create(uint32_t(w), uint32_t(h), LV_COLOR_FORMAT_ARGB8888, 0);
        if (!dst)
            return;
        pictures.push_back({id, dst});
    } else {
        bool same = true;
        for (int y = 0; y < h && same; y++)
            same = !memcmp(dst->data + size_t(y) * dst->header.stride, src->data + size_t(y) * src->header.stride, size_t(w) * 4);
        if (same)
            return; // нічого не змінилось — не перемальовувати
    }
    for (int y = 0; y < h; y++)
        memcpy(dst->data + size_t(y) * dst->header.stride, src->data + size_t(y) * src->header.stride, size_t(w) * 4);
    if (onFrame)
        onFrame(id);
}

#if NILKA_LITE
// Рядки — по одному, кожен у своєму стані Lua: пік — найважчий рядок, а не всі модулі теки разом (до 70 КБ). Значення на
// екрані — таск завершується; знову — touch(). interval і картки (nilka.draw) тут не діють.
void Host::run() {
    users::becomeSession();
    while (!quit) {
        std::vector<luart::WidgetInfo> list;
        std::vector<std::pair<std::string, int>> ch;
        uint32_t wait = 0;
        {
            ui::Lock lock;
            if (paused || !active || want.empty())
                return; // повернеться — ensureTask
            ch.swap(changes);
            taps.clear();
            const uint32_t now = os::millis();
            std::vector<std::string> due;
            for (auto it = later.begin(); it != later.end();) {
                const int32_t left = int32_t(it->second - now);
                if (left <= 0) {
                    due.push_back(it->first);
                    it = later.erase(it);
                } else {
                    wait = wait ? std::min(wait, uint32_t(left)) : uint32_t(left);
                    ++it;
                }
            }
            for (const luart::WidgetInfo& i : want)
                if (dirty || std::find(due.begin(), due.end(), i.id) != due.end() ||
                    std::any_of(ch.begin(), ch.end(), [&](const auto& c) { return c.first == i.id; }))
                    list.push_back(i);
            dirty = false;
        }
        if (list.empty()) {
            if (!wait)
                return;
            wake.wait(wait);
            continue;
        }
        for (const luart::WidgetInfo& i : list) {
            {
                ui::Lock lock;
                if (paused || !active || quit) { // не дорахували
                    dirty = true;
                    return;
                }
            }
            const std::string id = i.id, path = i.path;
            luart::Widget x(luart::Widget::Spec{
                "widgets", id, path, w, h, [this] { return quit.load(); }, [](const void*) {},
                [this, id, path](const luart::RowState* st) { rowState(id, path, st); }, luart::Widget::makePool("widgets")});
            x.start();
            x.step();
            const auto c = std::find_if(ch.rbegin(), ch.rend(), [&](const auto& v) { return v.first == id; });
            if (c != ch.rend()) { // повзунок крутять швидше, ніж рахуємо, — лише останнє
                x.change(c->second);
                x.step();
            }
        }
    }
}
#else
void Host::run() {
    users::becomeSession();
    const std::shared_ptr<luart::Widget::Pool> pool = luart::Widget::makePool("widgets");
    std::vector<std::unique_ptr<luart::Widget>> ws;
    uint32_t seen = serial.load() - 1, seenConfig = luart::configSerial(), seenRestart = restarts;
    while (!quit) {
        const uint32_t restart = restarts;
        if (restart != seenRestart) {
            seenRestart = restart;
            ws.clear();
            seen = serial.load() - 1;
        } else if (!active) {
            wake.wait(1000);
            continue;
        }
        if (serial != seen) {
            seen = serial;
            std::vector<luart::WidgetInfo> list;
            {
                ui::Lock lock;
                list = want;
            }
            for (auto it = ws.begin(); it != ws.end();) {
                const bool keep = !(*it)->failed() && std::any_of(list.begin(), list.end(), [&](const luart::WidgetInfo& i) {
                    return i.id == (*it)->id() && i.path == (*it)->path();
                });
                it = keep ? it + 1 : ws.erase(it);
            }
            for (const luart::WidgetInfo& i : list) {
                if (quit)
                    break;
                if (std::any_of(ws.begin(), ws.end(), [&](const std::unique_ptr<luart::Widget>& x) { return x->id() == i.id; }))
                    continue;
                const std::string id = i.id, path = i.path;
                ws.push_back(std::make_unique<luart::Widget>(luart::Widget::Spec{
                    "widgets", i.id, i.path, w, h, [this] { return quit.load(); }, [this, id](const void* b) { store(id, b); },
                    [this, id, path](const luart::RowState* st) { rowState(id, path, st); }, pool}));
                ws.back()->start();
                ws.back()->step(); // перший кадр — одразу, не чекаючи на решту
            }
        }
        if (luart::configSerial() != seenConfig) {
            seenConfig = luart::configSerial();
            for (auto& x : ws)
                x->checkConfig();
        }
        std::vector<std::string> t;
        std::vector<std::pair<std::string, int>> ch;
        std::vector<std::string> due;
        uint32_t next = 500;
        bool again = false;
        {
            ui::Lock lock;
            t.swap(taps);
            ch.swap(changes);
            std::swap(again, shown);
            const uint32_t now = os::millis();
            for (auto it = later.begin(); it != later.end();) {
                const int32_t left = int32_t(it->second - now);
                if (left <= 0) {
                    due.push_back(it->first);
                    it = later.erase(it);
                } else {
                    next = std::min(next, uint32_t(left));
                    ++it;
                }
            }
        }
        for (const std::string& id : due)
            for (auto& x : ws)
                if (x->id() == id)
                    x->refresh();
        for (const auto& c : ch)
            for (auto& x : ws)
                if (x->id() == c.first)
                    x->change(c.second);
        if (again) // повернулись на стіл (могли щось змінити в open()) — значення рядків заново
            for (auto& x : ws)
                x->refresh();
        for (const std::string& id : t)
            for (auto& x : ws)
                if (x->id() == id && !x->tap()) {
                    ui::Lock lock;
                    if (onNoTap)
                        onNoTap(id);
                }
        uint32_t wait = next;
        for (auto& x : ws)
            if (!quit)
                wait = std::min(wait, x->step());
        wake.wait(std::max<uint32_t>(wait, 10));
    }
}
#endif

} // namespace deskwidgets
