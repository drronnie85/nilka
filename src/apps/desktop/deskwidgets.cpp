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
} // namespace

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
}

Host::~Host() {
    ui::Lock lock;
    for (Picture& p : pictures)
        lv_draw_buf_destroy(p.buf);
}

void Host::start() {
    ui::Lock lock;
    ensureTask();
}

void Host::ensureTask() {
    if (running || quit || (NILKA_LITE && (want.empty() || !active || !memguard::enough(memguard::Kind::Command, "widgets"))))
        return;
    running = true;
    auto* self = new std::shared_ptr<Host>(shared_from_this());
    os::startTask("widgets", [](void* p) {
        std::shared_ptr<Host> h = std::move(*static_cast<std::shared_ptr<Host>*>(p));
        delete static_cast<std::shared_ptr<Host>*>(p);
        h->run();
    }, self, NILKA_STACK(24 * 1024, 12 * 1024), 1, -1, true);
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
    if (NILKA_LITE)
        ensureTask();
    wake.give();
}

void Host::restart() {
    restarts++;
    wake.give();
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
    if (NILKA_LITE)
        ensureTask();
    wake.give();
}

void Host::tap(const std::string& id) {
    taps.push_back(id);
    wake.give();
}

void Host::refreshSoon(const std::string& id) {
    const uint32_t now = os::millis();
    for (uint32_t ms : {400u, 1500u, 4000u})
        later.emplace_back(id, now + ms);
    wake.give();
}

void Host::change(const std::string& id, int v) {
    changes.emplace_back(id, v);
    wake.give();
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

void Host::run() {
    users::becomeSession();
    const std::shared_ptr<luart::Widget::Pool> pool = luart::Widget::makePool("widgets");
    std::vector<std::unique_ptr<luart::Widget>> ws;
    uint32_t seen = serial.load() - 1, seenConfig = luart::configSerial(), seenRestart = restarts;
    while (!quit) {
        if (NILKA_LITE) { // стіл не видно — віддати пам'ять (повернеться — ensureTask)
            ui::Lock lock;
            if (!active || want.empty()) {
                running = false;
                break;
            }
        }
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

} // namespace deskwidgets
