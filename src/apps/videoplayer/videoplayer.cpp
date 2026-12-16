#include "videoplayer.h"

#include <nilka.h>

#include <atomic>
#include <stdio.h>
#include <string.h>

#include "system/i18n.h"
#include "system/jpegframe.h"
#include "system/notify.h"
#include "system/screen.h"
#include "system/ui.h"
#include "system/theme.h"

namespace os = nilka::os;

constexpr uint32_t FRAME_MS = 33; // ~30 к/с: у файлі MJPEG частоти немає
constexpr size_t READ_CHUNK = 32 * 1024;
constexpr size_t MAX_FRAME = 1024 * 1024; // більший кадр — битий файл

// Спільне для застосунку і таску (живе, поки тримає хоч один)
struct VideoState {
    std::string path;
    int w = 0, h = 0;
    uint16_t* frontMem = nullptr;
    uint16_t* backMem = nullptr;
    lv_draw_buf_t buf{};
    lv_obj_t* scr = nullptr;
    lv_obj_t* view = nullptr; // під ui::Lock; nullptr — застосунок закрито
    std::atomic<bool> quit{false};
    std::atomic<bool> paused{false};
    std::string next; // під ui::Lock: перейти на інший файл (не порожній)
    std::string error;
    ~VideoState() {
        os::freeFrame(frontMem);
        os::freeFrame(backMem);
    }
};

namespace {

// Знайти маркер (FF xx) від from; npos — немає
size_t findMarker(const uint8_t* d, size_t n, size_t from, uint8_t m) {
    for (size_t i = from; i + 1 < n; i++)
        if (d[i] == 0xFF && d[i + 1] == m)
            return i;
    return SIZE_MAX;
}

void showError(VideoState* s, const char* text) {
    ui::Lock l;
    if (s->view) {
        lv_obj_t* lab = lv_label_create(s->scr);
        lv_label_set_text(lab, text);
        lv_obj_set_style_text_color(lab, lv_color_hex(0x8A929C), 0);
        lv_obj_center(lab);
    }
}

void videoTask(void* arg) {
    auto* holder = static_cast<std::shared_ptr<VideoState>*>(arg);
    std::shared_ptr<VideoState> s = *holder;
    delete holder;

    FILE* f = nilka::fs::open(s->path, "rb");
    if (!f) {
        showError(s.get(), ui::tr("Can't read file"));
        return;
    }
    // Кільце не потрібне: буфер з початком кадру на нулі, дочитуємо в хвіст
    size_t cap = 256 * 1024, len = 0;
    uint8_t* data = static_cast<uint8_t*>(os::reallocLarge(nullptr, cap));
    ui::JpegFrameDecoder dec;
    const lv_area_t area = {0, 0, s->w - 1, s->h - 1};
    uint32_t next = os::millis();
    int frames = 0;
    bool eof = false;
    while (data && !s->quit) {
        std::string other;
        {
            ui::Lock l;
            other.swap(s->next);
        }
        if (!other.empty()) { // інше відео — той самий таск і буфери
            fclose(f);
            f = nilka::fs::open(other, "rb");
            if (!f) {
                showError(s.get(), ui::tr("Can't read file"));
                break;
            }
            len = 0;
            frames = 0;
            eof = false;
            next = os::millis();
            continue;
        }
        if (s->paused) {
            os::sleepMs(20);
            next = os::millis();
            continue;
        }
        // Початок кадру (SOI) і кінець (EOI)
        size_t soi = findMarker(data, len, 0, 0xD8);
        size_t eoi = soi == SIZE_MAX ? SIZE_MAX : findMarker(data, len, soi + 2, 0xD9);
        if (eoi == SIZE_MAX) {
            if (soi != SIZE_MAX && soi > 0) { // зсунути початок кадру на нуль
                memmove(data, data + soi, len - soi);
                len -= soi;
            } else if (soi == SIZE_MAX) {
                len = len > 0 && data[len - 1] == 0xFF ? 1 : 0; // FF може бути першим байтом маркера
                if (len)
                    data[0] = 0xFF;
            }
            if (eof) { // кінець файлу — з початку
                if (frames == 0) {
                    showError(s.get(), ui::tr("Not a MJPEG video"));
                    break;
                }
                fseek(f, 0, SEEK_SET);
                len = 0;
                eof = false;
                continue;
            }
            if (cap - len < READ_CHUNK) {
                if (cap >= MAX_FRAME) { // кадр без кінця — пропустити
                    len = 0;
                    continue;
                }
                uint8_t* nd = static_cast<uint8_t*>(os::reallocLarge(data, cap * 2));
                if (!nd)
                    break;
                data = nd;
                cap *= 2;
            }
            const size_t r = fread(data + len, 1, READ_CHUNK, f);
            len += r;
            eof = r < READ_CHUNK;
            continue;
        }
        const size_t end = eoi + 2;
        const bool ok = dec.decode(data + soi, end - soi, s->backMem, s->w, s->h);
        memmove(data, data + end, len - end);
        len -= end;
        if (!ok)
            continue;
        frames++;
        // Темп
        const uint32_t now = os::millis();
        if (int32_t(next - now) > 0)
            os::sleepMs(next - now);
        next = (int32_t(os::millis() - next) > int32_t(FRAME_MS) * 3 ? os::millis() : next) + FRAME_MS;
        // Новий кадр — передній; LVGL показує його через той самий draw_buf
        lv_obj_t* scr;
        lv_obj_t* view;
        {
            ui::Lock l;
            if (!s->view)
                break;
            std::swap(s->frontMem, s->backMem);
            s->buf.data = reinterpret_cast<uint8_t*>(s->frontMem);
            s->buf.unaligned_data = s->frontMem;
            lv_image_cache_drop(&s->buf);
            scr = s->scr;
            view = s->view;
        }
        // На паузі поверх кадру значок — його складає LVGL
        if (s->paused || !ui::pushFrame(scr, view, s->frontMem, area) || s->paused) {
            ui::Lock l; // поверх щось є / анімація — хай LVGL перемалює сам
            if (s->view)
                lv_obj_invalidate(s->view);
        }
    }
    os::reallocLarge(data, 0);
    if (f)
        fclose(f);
}

} // namespace

VideoPlayerApp::VideoPlayerApp(std::vector<std::string> fs, int i)
    : App("video"), files(std::move(fs)), index(i < 0 ? 0 : i) {
    if (index >= int(files.size()))
        index = 0;
    path = files.empty() ? std::string() : files[size_t(index)];
    setFullscreen(true);
}

void VideoPlayerApp::onCreate() {
    lv_obj_t* scr = screen();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    st = std::make_shared<VideoState>();
    st->path = path;
    st->w = ui::screen().w;
    st->h = ui::screen().h;
    const size_t bytes = size_t(st->w) * st->h * 2;
    st->frontMem = static_cast<uint16_t*>(os::allocFrame(bytes));
    st->backMem = static_cast<uint16_t*>(os::allocFrame(bytes));
    if (!st->frontMem || !st->backMem) {
        lv_obj_t* lab = lv_label_create(scr);
        lv_label_set_text(lab, ui::tr("Out of memory"));
        lv_obj_center(lab);
        return;
    }
    memset(st->frontMem, 0, bytes);
    lv_draw_buf_init(&st->buf, uint32_t(st->w), uint32_t(st->h), LV_COLOR_FORMAT_RGB565_SWAPPED, uint32_t(st->w) * 2,
                     st->frontMem, uint32_t(bytes));
    st->view = lv_image_create(scr);
    lv_image_set_src(st->view, &st->buf);
    lv_obj_set_pos(st->view, 0, 0);
    st->scr = scr;

    pauseLabel = lv_label_create(scr);
    lv_label_set_text(pauseLabel, LV_SYMBOL_PAUSE);
    lv_obj_set_style_text_font(pauseLabel, ui::theme::font(48), 0);
    lv_obj_set_style_bg_color(pauseLabel, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(pauseLabel, LV_OPA_50, 0);
    lv_obj_set_style_pad_all(pauseLabel, 12, 0);
    lv_obj_set_style_radius(pauseLabel, LV_RADIUS_CIRCLE, 0);
    lv_obj_center(pauseLabel);
    lv_obj_add_flag(pauseLabel, LV_OBJ_FLAG_HIDDEN);

    // Стек: pushFrame домальовує смужку під статусбаром у цьому таску (як "lua push")
    os::startTask("video", videoTask, new std::shared_ptr<VideoState>(st), 14 * 1024, 2, 1); // pushFrame може рендерити LVGL (-O2 — більші кадри)
}

void VideoPlayerApp::onDestroy() {
    if (st) {
        st->quit = true;
        st->view = nullptr; // ми під Lock (LVGL-таск)
        st->scr = nullptr;
    }
}

void VideoPlayerApp::step(int d) {
    if (files.size() < 2 || !st || !st->view)
        return;
    index = (index + d + int(files.size())) % int(files.size());
    path = files[size_t(index)];
    st->next = path; // ми під Lock (LVGL-таск)
    st->paused = false;
    lv_obj_add_flag(pauseLabel, LV_OBJ_FLAG_HIDDEN);
    ui::notify(nilka::fs::basename(path), 1500);
}

bool VideoPlayerApp::onEvent(const nilka::Event& e) {
    using nilka::Gesture;
    if (e.type == nilka::EventType::KeyDown || e.type == nilka::EventType::KeyRepeat) {
        if (e.key == nilka::Key::Left) {
            step(-1);
            return true;
        }
        if (e.key == nilka::Key::Right) {
            step(1);
            return true;
        }
    }
    if (e.type == nilka::EventType::Gesture) {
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
    if (e.action == nilka::Action::Activate && st) {
        st->paused = !st->paused;
        if (st->paused)
            lv_obj_remove_flag(pauseLabel, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(pauseLabel, LV_OBJ_FLAG_HIDDEN);
        return true;
    }
    return false;
}
