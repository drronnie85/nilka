#include "imageviewer.h"

#include <atomic>
#include <cstring>

#include "system/imagecodec.h"
#include "system/screen.h"
#include "system/ui.h"
#include "system/i18n.h"

namespace fs = nilka::fs;

// Результат фонового декодування
struct ImageJob {
    std::string path;
    int maxW = 0, maxH = 0;
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    uint16_t* px = nullptr; // RGB565, w*h (PSRAM)
    int w = 0, h = 0; // після зменшення
    int srcW = 0, srcH = 0;
    std::string error;
    ~ImageJob() {
        nilka::os::reallocLarge(px, 0);
    }
};

namespace {

// Зменшення «найближчим сусідом» прямо під час декодування
struct FitSink : ui::image::Sink {
    ImageJob* j;
    explicit FitSink(ImageJob* j) : j(j) {
    }
    bool begin(int w, int h) override {
        j->srcW = w;
        j->srcH = h;
        // вписати в maxW x maxH, не збільшувати
        if (int64_t(w) * j->maxH > int64_t(h) * j->maxW) {
            j->w = w < j->maxW ? w : j->maxW;
            j->h = int(int64_t(h) * j->w / w);
        } else {
            j->h = h < j->maxH ? h : j->maxH;
            j->w = int(int64_t(w) * j->h / h);
        }
        if (j->w < 1)
            j->w = 1;
        if (j->h < 1)
            j->h = 1;
        j->px = static_cast<uint16_t*>(nilka::os::reallocLarge(nullptr, size_t(j->w) * j->h * 2));
        if (!j->px)
            return false;
        memset(j->px, 0, size_t(j->w) * j->h * 2);
        return true;
    }
    void block(int x0, int y0, int bw, int bh, const uint8_t* rgba) override {
        // які рядки/стовпці призначення потрапляють у блок
        const int dy0 = int((int64_t(y0) * j->h + j->srcH - 1) / j->srcH), dy1 = int((int64_t(y0 + bh) * j->h + j->srcH - 1) / j->srcH);
        const int dx0 = int((int64_t(x0) * j->w + j->srcW - 1) / j->srcW), dx1 = int((int64_t(x0 + bw) * j->w + j->srcW - 1) / j->srcW);
        for (int dy = dy0; dy < dy1 && dy < j->h; dy++) {
            const int sy = int(int64_t(dy) * j->srcH / j->h) - y0;
            if (sy < 0 || sy >= bh)
                continue;
            uint16_t* out = j->px + size_t(dy) * j->w;
            for (int dx = dx0; dx < dx1 && dx < j->w; dx++) {
                const int sx = int(int64_t(dx) * j->srcW / j->w) - x0;
                if (sx < 0 || sx >= bw)
                    continue;
                const uint8_t* p = rgba + (size_t(sy) * bw + sx) * 4;
                // альфа — на чорному тлі
                const uint32_t a = p[3];
                out[dx] = lv_color_to_u16(lv_color_make(uint8_t(p[0] * a / 255), uint8_t(p[1] * a / 255), uint8_t(p[2] * a / 255)));
            }
        }
    }
};

void decodeTask(void* arg) {
    auto* holder = static_cast<std::shared_ptr<ImageJob>*>(arg);
    std::shared_ptr<ImageJob> j = *holder;
    delete holder;
    size_t n = 0;
    uint8_t* d = ui::image::readFile(j->path, n);
    if (!d) {
        j->error = ui::tr("Can't read file");
    } else if (!j->cancel) {
        FitSink sink(j.get());
        j->error = ui::image::decode(d, n, sink);
        if (!j->error.empty())
            j->error = ui::tr(j->error.c_str());
    }
    nilka::os::reallocLarge(d, 0);
    j->done = true;
}

} // namespace

ImageViewerApp::ImageViewerApp(std::vector<std::string> f, int i) : App("imageviewer"), files(std::move(f)), index(i) {
    setFullscreen(true);
}

void ImageViewerApp::onCreate() {
    lv_obj_t* scr = screen();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    img = lv_image_create(scr);
    lv_obj_center(img);
    status = lv_label_create(scr);
    lv_obj_center(status);
    lv_obj_set_style_text_color(status, lv_color_hex(0x8A929C), 0);
    info = lv_label_create(scr);
    lv_obj_set_style_bg_color(info, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(info, LV_OPA_70, 0);
    lv_obj_set_style_pad_all(info, 6, 0);
    lv_obj_set_style_radius(info, 8, 0);
    lv_obj_set_style_text_align(info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(info, ui::screen().safeW());
    lv_label_set_long_mode(info, LV_LABEL_LONG_WRAP);
    lv_obj_align(info, LV_ALIGN_BOTTOM_MID, 0, ui::screen().round ? -40 : -8);
    lv_obj_add_flag(info, LV_OBJ_FLAG_HIDDEN);
    timer = lv_timer_create(onTimer, 50, this);
    load(index);
}

void ImageViewerApp::onDestroy() {
    lv_timer_delete(timer);
    dropGif();
    if (job)
        job->cancel = true;
    lv_image_set_src(img, nullptr);
    if (buf)
        lv_draw_buf_destroy(buf);
}

void ImageViewerApp::dropGif() {
    if (gif) {
        lv_obj_delete(gif);
        gif = nullptr;
    }
    nilka::os::reallocLarge(gifData, 0);
    gifData = nullptr;
}

bool ImageViewerApp::loadGif(const std::string& path) {
    size_t n = 0;
    gifData = ui::image::readFile(path, n);
    if (!gifData)
        return false;
    gifDsc = {};
    gifDsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    gifDsc.header.cf = LV_COLOR_FORMAT_RAW;
    gifDsc.data = gifData;
    gifDsc.data_size = uint32_t(n);
    gif = lv_gif_create(screen());
    lv_gif_set_src(gif, &gifDsc);
    const int32_t w = lv_image_get_src_width(gif), h = lv_image_get_src_height(gif);
    if (w <= 0 || h <= 0) {
        dropGif();
        return false;
    }
    // Вписати в екран: зменшити або збільшити (не більше ніж утричі — дрібні GIF розмиваються)
    const ui::Screen& s = ui::screen();
    int32_t scale = w * s.h > h * s.w ? s.w * 256 / w : s.h * 256 / h;
    if (scale > 3 * 256)
        scale = 3 * 256;
    lv_image_set_scale(gif, uint32_t(scale));
    lv_obj_center(gif);
    lv_obj_move_to_index(gif, 0); // під підписами
    lv_label_set_text(info, (fs::basename(path) + "\nGIF " + std::to_string(w) + " x " + std::to_string(h) +
                             (files.size() > 1 ? "   " + std::to_string(index + 1) + "/" + std::to_string(files.size()) : ""))
                                .c_str());
    return true;
}

void ImageViewerApp::load(int i) {
    if (job && !job->done)
        return; // ще декодує попереднє
    index = i;
    dropGif();
    if (ui::image::isGifPath(files[size_t(i)])) {
        lv_image_set_src(img, nullptr);
        if (buf) {
            lv_draw_buf_destroy(buf);
            buf = nullptr;
        }
        if (loadGif(files[size_t(i)])) {
            lv_obj_add_flag(status, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_label_set_text(status, ui::tr("Can't read file"));
            lv_obj_remove_flag(status, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    lv_label_set_text(status, ui::tr("Loading..."));
    lv_obj_remove_flag(status, LV_OBJ_FLAG_HIDDEN);
    job = std::make_shared<ImageJob>();
    job->path = files[size_t(i)];
    job->maxW = ui::screen().w;
    job->maxH = ui::screen().h;
    nilka::os::startTask("image", decodeTask, new std::shared_ptr<ImageJob>(job), 8192, 2, 0);
}

void ImageViewerApp::step(int d) {
    if (files.size() < 2)
        return;
    const int n = int(files.size());
    load(((index + d) % n + n) % n);
}

void ImageViewerApp::onTimer(lv_timer_t* t) {
    auto* self = static_cast<ImageViewerApp*>(lv_timer_get_user_data(t));
    std::shared_ptr<ImageJob> j = self->job;
    if (!j || !j->done)
        return;
    if (!j->error.empty() && !j->px) {
        lv_label_set_text(self->status, j->error.c_str());
        lv_image_set_src(self->img, nullptr);
    } else {
        lv_draw_buf_t* nb = lv_draw_buf_create(uint32_t(j->w), uint32_t(j->h), LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
        if (nb) {
            for (int y = 0; y < j->h; y++)
                memcpy(static_cast<uint8_t*>(nb->data) + size_t(y) * nb->header.stride, j->px + size_t(y) * j->w, size_t(j->w) * 2);
            lv_image_set_src(self->img, nb);
            if (self->buf)
                lv_draw_buf_destroy(self->buf);
            self->buf = nb;
            lv_obj_center(self->img);
            lv_obj_add_flag(self->status, LV_OBJ_FLAG_HIDDEN);
            if (!j->error.empty()) { // частково (напр., битий кінець JPEG)
                lv_label_set_text(self->status, j->error.c_str());
                lv_obj_remove_flag(self->status, LV_OBJ_FLAG_HIDDEN);
            }
        } else {
            lv_label_set_text(self->status, ui::tr("Out of memory"));
        }
    }
    const std::string text = fs::basename(j->path) + "\n" + std::to_string(j->srcW) + " x " + std::to_string(j->srcH) +
                             (self->files.size() > 1 ? "   " + std::to_string(self->index + 1) + "/" + std::to_string(self->files.size()) : "");
    lv_label_set_text(self->info, text.c_str());
    self->job.reset();
}

bool ImageViewerApp::onEvent(const nilka::Event& e) {
    using nilka::Action;
    using nilka::Gesture;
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
    switch (e.action) {
        case Action::Next:
            step(1);
            return true;
        case Action::Prev:
            step(-1);
            return true;
        case Action::Activate:
            infoShown = !infoShown;
            if (infoShown)
                lv_obj_remove_flag(info, LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(info, LV_OBJ_FLAG_HIDDEN);
            return true;
        default:
            return false;
    }
}
