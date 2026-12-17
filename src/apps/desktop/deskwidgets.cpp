#include "deskwidgets.h"

#include <string.h>

#include <algorithm>

#include "system/ui.h"
#include "system/users.h"

namespace os = nilka::os;

namespace deskwidgets {

std::vector<std::string> layout() {
    return luart::splitIds(users::prefString("desktop", "widgets", "clock"));
}

void setLayout(const std::vector<std::string>& ids) {
    users::putPrefString("desktop", "widgets", luart::joinIds(ids));
}

Host::Host(int w, int h, Frame onFrame, NoTap onNoTap)
    : w(w), h(h), onFrame(std::move(onFrame)), onNoTap(std::move(onNoTap)) {
}

Host::~Host() {
    ui::Lock lock;
    for (Picture& p : pictures)
        lv_draw_buf_destroy(p.buf);
}

void Host::start() {
    auto* self = new std::shared_ptr<Host>(shared_from_this());
    os::startTask("widgets", [](void* p) {
        std::shared_ptr<Host> h = std::move(*static_cast<std::shared_ptr<Host>*>(p));
        delete static_cast<std::shared_ptr<Host>*>(p);
        h->run();
    }, self, 24 * 1024, 1, -1, true);
}

void Host::detach() {
    quit = true;
    onFrame = nullptr;
    onNoTap = nullptr;
    wake.give();
}

void Host::setActive(bool on) {
    active = on;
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
    wake.give();
}

void Host::tap(const std::string& id) {
    taps.push_back(id);
    wake.give();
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
    users::become(users::session().empty() ? users::DEFAULT_USER : users::session());
    std::vector<std::unique_ptr<luart::Widget>> ws;
    uint32_t seen = serial.load() - 1, seenConfig = luart::configSerial();
    while (!quit) {
        if (!active) {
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
                const std::string id = i.id;
                ws.push_back(std::make_unique<luart::Widget>(luart::Widget::Spec{
                    "widgets", i.id, i.path, w, h, [this] { return quit.load(); }, [this, id](const void* b) { store(id, b); }}));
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
        {
            ui::Lock lock;
            t.swap(taps);
        }
        for (const std::string& id : t)
            for (auto& x : ws)
                if (x->id() == id && !x->tap()) {
                    ui::Lock lock;
                    if (onNoTap)
                        onNoTap(id);
                }
        uint32_t wait = 500;
        for (auto& x : ws)
            if (!quit)
                wait = std::min(wait, x->step());
        wake.wait(std::max<uint32_t>(wait, 10));
    }
}

} // namespace deskwidgets
