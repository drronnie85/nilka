#include "madplayer.h"

#include <nilka.h>

#include "mediaview.h"
#include "system/appmanager.h"
#include "system/imagecodec.h"
#include "system/screen.h"

namespace fs = nilka::fs;

constexpr uint32_t SCROLL_HOLD_MS = 800;

// ---------------------------------------------------------------- MediaView

MediaView::MediaView(lv_obj_t* screen) : scr(screen) {
    const ui::Screen& s = ui::screen();
    root = lv_obj_create(scr);
    lv_obj_remove_style_all(root);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_size(root, s.w, s.h);
    safe = lv_obj_create(root);
    lv_obj_remove_style_all(safe);
    lv_obj_remove_flag(safe, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(safe, s.safe.x1, s.safe.y1);
    lv_obj_set_size(safe, s.safeW(), s.safeH());
}

MediaView::~MediaView() {
    lv_obj_delete(root);
}

// ---------------------------------------------------------------- MadPlayerApp

MadPlayerApp::Kind MadPlayerApp::kindOf(const std::string& p) {
    if (nilka::audio::isAudioPath(p))
        return Kind::Audio;
    if (ui::image::isImagePath(p) || ui::image::isGifPath(p))
        return Kind::Image;
    if (ui::image::isVideoPath(p))
        return Kind::Video;
    return Kind::None;
}

void MadPlayerApp::openFile(const std::string& path) {
    std::vector<std::string> files;
    int index = 0;
    std::vector<fs::Entry> list;
    fs::list(fs::parent(path), list);
    for (const fs::Entry& e : list) {
        const std::string p = fs::join(fs::parent(path), e.name);
        if (e.dir || kindOf(p) == Kind::None)
            continue;
        if (p == path)
            index = int(files.size());
        files.push_back(p);
    }
    if (files.empty())
        files.push_back(path);
    ui::AppManager::open(new MadPlayerApp(std::move(files), index));
}

MadPlayerApp::MadPlayerApp(std::vector<std::string> f, int i) : App("madplayer"), files(std::move(f)), index(i) {
    setFullscreen(true);
    keep->who = name();
    setKeepAwake(keep);
}

MadPlayerApp::~MadPlayerApp() = default;

void MadPlayerApp::onCreate() {
    lv_obj_set_style_bg_color(screen(), lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen(), LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(screen(), lv_color_white(), 0); // тло чорне в будь-якій темі
    timer = lv_timer_create(
        [](lv_timer_t* t) {
            static_cast<MadPlayerApp*>(lv_timer_get_user_data(t))->tick();
        },
        33, this);
    show();
}

void MadPlayerApp::onDestroy() {
    lv_timer_delete(timer);
    view.reset();
}

void MadPlayerApp::show() {
    pending = false;
    const std::string& path = files[size_t(index)];
    const Kind k = kindOf(path);
    if (!view || k != kind) {
        view.reset(); // спершу звільнити пам'ять і звук старого
        view = k == Kind::Audio ? makeAudioView(screen()) : k == Kind::Video ? makeVideoView(screen()) : makeImageView(screen());
        kind = k;
    }
    view->open(path, files.size() > 1 ? std::to_string(index + 1) + "/" + std::to_string(files.size()) : std::string());
}

void MadPlayerApp::step(int d) {
    const int n = int(files.size());
    if (n < 2)
        return;
    index = ((index + d) % n + n) % n;
    pending = true; // покаже tick(): швидке гортання не відкриває проміжні
}

// Енкодер / ↑↓ : d > 0 — за годинниковою / вгору
void MadPlayerApp::turn(int d) {
    const uint32_t now = nilka::os::millis();
    const bool scrolling = scrolled && now - scrolledAt < SCROLL_HOLD_MS;
    if (view->hasVolume() && !scrolling) {
        view->volume(d * 5);
        return;
    }
    step(d);
    scrolled = true;
    scrolledAt = now;
}

void MadPlayerApp::nextTrack() {
    for (int i = index + 1; i < int(files.size()); i++)
        if (kindOf(files[size_t(i)]) == Kind::Audio) { // обкладинки між треками — пропустити
            index = i;
            show();
            return;
        }
}

void MadPlayerApp::tick() {
    view->tick();
    if (pending) {
        if (!view->busy())
            show();
    } else if (view->ended()) {
        nextTrack();
    }
    keep->on = view->keepAwake();
}

bool MadPlayerApp::onEvent(const nilka::Event& e) {
    using nilka::EventType;
    using nilka::Gesture;
    using nilka::Key;
    if (e.type == EventType::Rotate) {
        turn(e.delta);
        return true;
    }
    if (e.type == EventType::KeyDown || e.type == EventType::KeyRepeat) {
        switch (e.key) {
            case Key::Up: // список: вгору — попередній, гучність: вгору — гучніше
                turn(view->hasVolume() ? 1 : -1);
                return true;
            case Key::Down:
                turn(view->hasVolume() ? -1 : 1);
                return true;
            case Key::Left:
                step(-1);
                return true;
            case Key::Right:
                step(1);
                return true;
            default:
                break;
        }
    }
    if (e.type == EventType::Gesture) {
        const Gesture g = e.gesture;
        if (g == Gesture::SwipeLeft || g == Gesture::ToLeft || g == Gesture::FromRight || g == Gesture::RightToLeft) {
            step(1);
            return true;
        }
        if (g == Gesture::SwipeRight || g == Gesture::ToRight || g == Gesture::FromLeft || g == Gesture::LeftToRight) {
            step(-1);
            return true;
        }
    }
    if (e.action == nilka::Action::Activate) {
        view->activate();
        return true;
    }
    return false;
}
