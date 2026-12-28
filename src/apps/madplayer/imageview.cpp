// MadPlayer: зображення (BMP, PNG, JPEG — у фоновому таску; GIF — lv_gif, файл цілком у PSRAM), вписані в екран.
// Назва й розмір — там, де в музики назва й час (audioview.cpp); тап — сховати / показати.
#include "mediaview.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <vector>

#include <nilka.h>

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
    std::vector<lv_draw_buf_t*> strips; // без PSRAM замість px: по STRIP рядків — суцільних 64 КБ на екран там не буває
    int w = 0, h = 0; // після зменшення
    int srcW = 0, srcH = 0;
    std::string error;
    ~ImageJob() {
        nilka::os::reallocLarge(px, 0);
        for (lv_draw_buf_t* b : strips)
            lv_draw_buf_destroy(b);
    }
    uint16_t* row(int y) const {
        if (!NILKA_LITE)
            return px + size_t(y) * w;
        const lv_draw_buf_t* b = strips[size_t(y / STRIP)];
        return reinterpret_cast<uint16_t*>(b->data + size_t(y % STRIP) * b->header.stride);
    }
    static constexpr int STRIP = 8;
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
        if (NILKA_LITE) {
            for (int y = 0; y < j->h; y += ImageJob::STRIP) {
                const int rows = std::min(ImageJob::STRIP, j->h - y);
                lv_draw_buf_t* b = nilka::os::roomForScript(size_t(j->w) * size_t(rows) * 2)
                                       ? lv_draw_buf_create(uint32_t(j->w), uint32_t(rows), LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO)
                                       : nullptr;
                if (!b)
                    return false;
                lv_draw_buf_clear(b, nullptr);
                j->strips.push_back(b);
            }
            return true;
        }
        j->px = static_cast<uint16_t*>(nilka::os::reallocLarge(nullptr, size_t(j->w) * j->h * 2));
        if (!j->px)
            return false;
        memset(j->px, 0, size_t(j->w) * j->h * 2);
        return true;
    }
    bool cancelled() override {
        return j->cancel;
    }
    void block(int x0, int y0, int bw, int bh, const uint8_t* rgba) override {
        // які рядки/стовпці призначення потрапляють у блок
        const int dy0 = int((int64_t(y0) * j->h + j->srcH - 1) / j->srcH), dy1 = int((int64_t(y0 + bh) * j->h + j->srcH - 1) / j->srcH);
        const int dx0 = int((int64_t(x0) * j->w + j->srcW - 1) / j->srcW), dx1 = int((int64_t(x0 + bw) * j->w + j->srcW - 1) / j->srcW);
        for (int dy = dy0; dy < dy1 && dy < j->h; dy++) {
            const int sy = int(int64_t(dy) * j->srcH / j->h) - y0;
            if (sy < 0 || sy >= bh)
                continue;
            uint16_t* out = j->row(dy);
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
    if (NILKA_LITE) { // файл — потоком, не цілком
        if (!nilka::os::survive("image", [&] {
                FitSink sink(j.get());
                j->error = ui::image::decodeFile(j->path, "/tmp/.image.tmp", sink);
            }))
            j->error = "out of memory";
        if (!j->error.empty())
            j->error = ui::tr(j->error == "image too big" ? "out of memory" : j->error.c_str());
        j->done = true;
        return;
    }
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

class ImageView : public MediaView {
public:
    explicit ImageView(lv_obj_t* screen);
    ~ImageView() override;
    void open(const std::string& path, const std::string& pos) override;
    bool busy() const override {
        return job != nullptr;
    }
    void activate() override {
        infoShown = !infoShown;
        refresh();
    }
    void showVolume() override {
        volumeShownAt = nilka::os::millis() | 1; // 0 — не показується
        refresh();
    }
    void tick() override;

private:
    bool loadGif(const std::string& path);
    void dropGif();
    void dropImage() {
        setImage(nullptr);
        if (buf)
            lv_draw_buf_destroy(buf);
        buf = nullptr;
        if (sheet)
            lv_obj_delete(sheet);
        sheet = nullptr;
        for (lv_draw_buf_t* b : strips)
            lv_draw_buf_destroy(b);
        strips.clear();
    }
    void showStrips(ImageJob& j);
    void setImage(lv_draw_buf_t* b) { // nullptr — немає (порожній lv_image сипав би попередженнями)
        lv_image_set_src(img, b);
        lv_obj_set_flag(img, LV_OBJ_FLAG_HIDDEN, !b);
    }
    lv_obj_t* makePill();
    void setTitle(const std::string& path);
    void refresh();

    std::string pos;
    std::string size; // "GIF 240 x 240"; під час декодування — "Loading..."
    std::shared_ptr<ImageJob> job;
    lv_obj_t* img = nullptr;
    lv_obj_t* sheet = nullptr; // без PSRAM: зображення зі смуг
    std::vector<lv_draw_buf_t*> strips;
    lv_obj_t* titleLbl = nullptr;
    lv_obj_t* sizeLbl = nullptr;
    lv_obj_t* status = nullptr;
    lv_draw_buf_t* buf = nullptr;
    uint32_t volumeShownAt = 0;
    static bool infoShown; // на всі зображення, доки ОС працює
    lv_obj_t* gif = nullptr;
    uint8_t* gifData = nullptr;
    lv_image_dsc_t gifDsc{};
};

bool ImageView::infoShown = true;

constexpr int32_t PILL_X = 10, PILL_Y = 3; // поля підкладки: текст лишається точно на місці підписів музики

lv_obj_t* ImageView::makePill() {
    lv_obj_t* l = lv_label_create(safe);
    lv_label_set_text(l, "");
    lv_obj_set_style_bg_color(l, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_60, 0);
    lv_obj_set_style_pad_hor(l, PILL_X, 0);
    lv_obj_set_style_pad_ver(l, PILL_Y, 0);
    lv_obj_set_style_radius(l, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

ImageView::ImageView(lv_obj_t* screen) : MediaView(screen) {
    img = lv_image_create(root);
    lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_center(img);
    status = lv_label_create(root);
    lv_obj_center(status);
    lv_obj_set_style_text_color(status, lv_color_hex(0x8A929C), 0);
    lv_obj_move_foreground(safe); // підписи — над зображенням
    const bool round = ui::screen().round;
    titleLbl = makePill();
    lv_obj_align(titleLbl, LV_ALIGN_TOP_MID, 0, (round ? 8 : 2) - PILL_Y);
    sizeLbl = makePill();
    if (round)
        lv_obj_align(sizeLbl, LV_ALIGN_BOTTOM_MID, 0, -44 + PILL_Y);
    else
        lv_obj_align(sizeLbl, LV_ALIGN_BOTTOM_LEFT, 8 - PILL_X, -6 + PILL_Y);
}

ImageView::~ImageView() {
    dropGif();
    if (job)
        job->cancel = true;
    dropImage();
}

void ImageView::showStrips(ImageJob& j) {
    dropImage();
    strips.swap(j.strips);
    sheet = lv_obj_create(root);
    lv_obj_remove_style_all(sheet);
    lv_obj_set_size(sheet, j.w, j.h);
    lv_obj_center(sheet);
    lv_obj_remove_flag(sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_move_to_index(sheet, 0); // під підписами
    for (size_t i = 0; i < strips.size(); i++) {
        lv_obj_t* s = lv_image_create(sheet);
        lv_image_set_src(s, strips[i]);
        lv_obj_set_pos(s, 0, int32_t(i) * ImageJob::STRIP);
    }
    lv_obj_add_flag(status, LV_OBJ_FLAG_HIDDEN);
    if (!j.error.empty()) { // частково
        lv_label_set_text(status, j.error.c_str());
        lv_obj_remove_flag(status, LV_OBJ_FLAG_HIDDEN);
    }
}

void ImageView::dropGif() {
    if (gif) {
        lv_obj_delete(gif);
        gif = nullptr;
    }
    nilka::os::reallocLarge(gifData, 0);
    gifData = nullptr;
}

bool ImageView::loadGif(const std::string& path) {
    size_t n = 0;
    gifData = ui::image::readFile(path, n);
    if (!gifData)
        return false;
    gifDsc = {};
    gifDsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    gifDsc.header.cf = LV_COLOR_FORMAT_RAW;
    gifDsc.data = gifData;
    gifDsc.data_size = uint32_t(n);
    gif = lv_gif_create(root);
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
    size = "GIF " + std::to_string(w) + " x " + std::to_string(h);
    return true;
}

void ImageView::setTitle(const std::string& path) {
    const std::string t = (pos.empty() ? "" : pos + "  ") + fs::basename(path);
    lv_point_t sz;
    lv_text_get_size(&sz, t.c_str(), lv_obj_get_style_text_font(titleLbl, 0), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const int32_t maxW = ui::screen().safeW() - (ui::screen().round ? 0 : 16);
    const bool fits = sz.x + 2 * PILL_X <= maxW;
    lv_label_set_text(titleLbl, t.c_str());
    lv_label_set_long_mode(titleLbl, fits ? LV_LABEL_LONG_CLIP : LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(titleLbl, fits ? LV_SIZE_CONTENT : maxW);
}

// Підписи: назва — якщо не сховали; унизу — гучність (щойно змінили) або розмір
void ImageView::refresh() {
    if (volumeShownAt && int32_t(nilka::os::millis() - volumeShownAt) >= int32_t(VOLUME_SHOW_MS))
        volumeShownAt = 0;
    const std::string line = volumeShownAt ? volumeText() : infoShown ? size : std::string();
    if (line != lv_label_get_text(sizeLbl))
        lv_label_set_text(sizeLbl, line.c_str());
    if (lv_obj_has_flag(sizeLbl, LV_OBJ_FLAG_HIDDEN) != line.empty())
        lv_obj_set_flag(sizeLbl, LV_OBJ_FLAG_HIDDEN, line.empty());
    if (lv_obj_has_flag(titleLbl, LV_OBJ_FLAG_HIDDEN) == infoShown)
        lv_obj_set_flag(titleLbl, LV_OBJ_FLAG_HIDDEN, !infoShown);
}

void ImageView::open(const std::string& path, const std::string& where) {
    if (job)
        return; // ще декодує попереднє
    pos = where;
    size.clear();
    setTitle(path);
    dropGif();
    if (ui::image::isGifPath(path)) {
        dropImage();
        if (loadGif(path)) {
            lv_obj_add_flag(status, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_label_set_text(status, ui::tr("Can't read file"));
            lv_obj_remove_flag(status, LV_OBJ_FLAG_HIDDEN);
        }
        refresh();
        return;
    }
    if (NILKA_LITE) // два зображення водночас не вмістяться
        dropImage();
    lv_obj_add_flag(status, LV_OBJ_FLAG_HIDDEN);
    size = ui::tr("Loading...");
    refresh();
    job = std::make_shared<ImageJob>();
    job->path = path;
    job->maxW = ui::screen().w;
    job->maxH = ui::screen().h;
    nilka::os::startTask("image", decodeTask, new std::shared_ptr<ImageJob>(job), 8192, 2, 0);
}

void ImageView::tick() {
    if (volumeShownAt)
        refresh();
    std::shared_ptr<ImageJob> j = job;
    if (!j || !j->done)
        return;
    if (NILKA_LITE && !j->strips.empty() && (j->error.empty() || int(j->strips.size()) * ImageJob::STRIP >= j->h)) {
        showStrips(*j);
    } else if (!j->error.empty() && !j->px) {
        lv_label_set_text(status, j->error.c_str());
        lv_obj_remove_flag(status, LV_OBJ_FLAG_HIDDEN);
        setImage(nullptr);
    } else {
        lv_draw_buf_t* nb = lv_draw_buf_create(uint32_t(j->w), uint32_t(j->h), LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
        if (nb) {
            for (int y = 0; y < j->h; y++)
                memcpy(static_cast<uint8_t*>(nb->data) + size_t(y) * nb->header.stride, j->px + size_t(y) * j->w, size_t(j->w) * 2);
            setImage(nb);
            if (buf)
                lv_draw_buf_destroy(buf);
            buf = nb;
            lv_obj_center(img);
            lv_obj_add_flag(status, LV_OBJ_FLAG_HIDDEN);
            if (!j->error.empty()) { // частково (напр., битий кінець JPEG)
                lv_label_set_text(status, j->error.c_str());
                lv_obj_remove_flag(status, LV_OBJ_FLAG_HIDDEN);
            }
        } else {
            lv_label_set_text(status, ui::tr("Out of memory"));
            lv_obj_remove_flag(status, LV_OBJ_FLAG_HIDDEN);
        }
    }
    size = j->srcW > 0 ? std::to_string(j->srcW) + " x " + std::to_string(j->srcH) : std::string();
    refresh();
    job.reset();
}

} // namespace

std::unique_ptr<MediaView> makeImageView(lv_obj_t* screen) {
    return std::make_unique<ImageView>(screen);
}
