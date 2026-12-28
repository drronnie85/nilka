#include "splash.h"

#include <lvgl.h>

#include <atomic>
#include <memory>
#include <new>
#include <string>
#include <string.h>

#include <nilka.h>

#include "imagecodec.h"
#include "screen.h"
#include "ui.h"

#if !NILKA_LITE

namespace ui {
namespace splash {

namespace {

lv_obj_t* scr = nullptr;
uint8_t* data = nullptr;
lv_image_dsc_t dsc;
lv_obj_t* gifObj = nullptr;
uint32_t shownAt = 0;
std::atomic<bool> cycleDone{false};

constexpr uint32_t MIN_MS = 1000;
constexpr uint32_t MAX_MS = 20000; // битий GIF кінця не дає — не тримати старт вічно

void onDelete(lv_event_t*) {
    nilka::os::reallocLarge(data, 0);
    data = nullptr;
}

} // namespace

void show() {
    size_t n = 0;
    data = ui::image::readFile(PATH, n);
    if (!data)
        return;
    dsc = {};
    dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc.header.cf = LV_COLOR_FORMAT_RAW;
    dsc.data = data;
    dsc.data_size = uint32_t(n);
    scr = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, onDelete, LV_EVENT_DELETE, nullptr);
    lv_obj_t* gif = lv_gif_create(scr);
    lv_gif_set_src(gif, &dsc);
    lv_gif_set_loop_count(gif, 1); // один цикл, тоді READY і завмирає на останньому кадрі
    lv_obj_add_event_cb(gif, [](lv_event_t*) { cycleDone = true; }, LV_EVENT_READY, nullptr);
    const int32_t w = lv_image_get_src_width(gif), h = lv_image_get_src_height(gif);
    if (w <= 0 || h <= 0) {
        lv_obj_delete(scr);
        scr = nullptr;
        return;
    }
    // Вписати: на круглому — у вписаний квадрат, щоб кути картинки не обрізало колом
    const Screen& s = screen();
    const int32_t bw = s.round ? s.safeW() : s.w, bh = s.round ? s.safeH() : s.h;
    int32_t scale = w * bh > h * bw ? bw * 256 / w : bh * 256 / h;
    if (scale > 256)
        scale = 256; // більшою не робимо: 1:1 чіткіше й швидше
    lv_image_set_scale(gif, uint32_t(scale));
    lv_obj_center(gif);
    lv_screen_load(scr);
    gifObj = gif;
    shownAt = nilka::os::millis();
}

void wait() {
    if (!scr)
        return;
    uint32_t ms = 0;
    while ((ms = nilka::os::millis() - shownAt) < MAX_MS) {
        if (cycleDone) {
            if (ms >= MIN_MS)
                break;
            Lock l;
            cycleDone = false;
            lv_gif_restart(gifObj);
            lv_gif_set_loop_count(gifObj, 1); // restart скидає
        }
        nilka::os::sleepMs(10);
    }
    nilka::os::log("[splash] %u ms\n", unsigned(ms));
}

void hide() {
    if (!scr)
        return;
    lv_obj_delete_delayed(scr, 600); // робочий стіл може ще виїжджати анімацією поверх
    scr = gifObj = nullptr;
}

} // namespace splash
} // namespace ui

#else // Без PSRAM: декодерові GIF треба ~5 байтів на піксель. Кадри — у прошивці (tools/gen_boot.py), один потік deflate з
      // вікном 4 КБ; рядки йдуть просто в буфер передачі. Тимчасово ~20 КБ RAM, повного кадру немає ніде.

#include "shell/gzstream.h"

#ifndef NILKA_SIM
extern const uint8_t bootStart[] asm("_binary_src_system_boot_lite_bin_start");
extern const uint8_t bootEnd[] asm("_binary_src_system_boot_lite_bin_end");
#endif

namespace ui {
namespace splash {

namespace {

constexpr uint32_t MAX_MS = 20000;
[[maybe_unused]] constexpr size_t WINDOW = 4096; // zlib wbits=12 у gen_boot.py

lv_obj_t* scr = nullptr;
std::atomic<bool> done{false};

#ifndef NILKA_SIM
// u16 LE: ширина, висота, кадрів, кольорів; палітра (RGB565, байти панелі); тривалості кадрів, мс; deflate — індекси кольорів
struct Player {
    const uint8_t* p = bootStart;
    const uint16_t w = u16(), h = u16(), frames = u16(), colors = u16();
    const uint8_t* const palette = p;
    const uint8_t* const times = p + colors * 2;
    const uint8_t* z = times + frames * 2;

    std::unique_ptr<uint8_t[]> rows; // індекси смуги, що наповнюється
    int32_t band = 0, y = 0;
    size_t have = 0;
    int frame = 0;
    uint32_t due = 0, late = 0;

    uint16_t u16() {
        const uint16_t v = uint16_t(p[0] | p[1] << 8);
        p += 2;
        return v;
    }

    bool showBand(int32_t n) {
        return pushRows(scr, y, n, [this, n](uint16_t* dst) {
            for (size_t i = 0; i < size_t(n) * w; i++)
                memcpy(dst + i, palette + rows[i] * 2, 2);
        });
    }

    bool take(const uint8_t* d, size_t n) {
        while (n) {
            const int32_t want = LV_MIN(band, h - y);
            const size_t k = LV_MIN(n, size_t(want) * w - have);
            memcpy(rows.get() + have, d, k);
            have += k;
            d += k;
            n -= k;
            if (have < size_t(want) * w)
                break;
            if (y == 0) { // час попереднього кадру вийшов — починаємо цей
                const int32_t wait = int32_t(due - nilka::os::millis());
                if (wait > 0)
                    nilka::os::sleepMs(uint32_t(wait));
                else if (-wait > int32_t(late))
                    late = uint32_t(-wait);
                due = nilka::os::millis() + LV_MIN(wait, 0) + times[frame * 2] + (times[frame * 2 + 1] << 8);
            }
            if (!showBand(want))
                return false;
            have = 0;
            y += want;
            if (y >= h) {
                y = 0;
                if (++frame >= frames)
                    return false; // усе показано
            }
        }
        return true;
    }

    void run() {
        band = maxPushRows();
        rows.reset(new (std::nothrow) uint8_t[size_t(band) * w]);
        if (!rows)
            return;
        const uint32_t t0 = nilka::os::millis();
        while (!pushRows(scr, 0, 1, [this](uint16_t* dst) { memset(dst, 0, size_t(w) * 2); })) { // LVGL ще не показав чорного
            if (nilka::os::millis() - t0 > 1000)
                return;
            nilka::os::sleepMs(5);
        }
        due = nilka::os::millis();
        std::string err;
        gz::inflate(
            [this](uint8_t* b, size_t n) {
                n = LV_MIN(n, size_t(bootEnd - z));
                memcpy(b, z, n);
                z += n;
                return n;
            },
            [this](const uint8_t* d, size_t n) { return take(d, n); }, err, WINDOW);
        const int32_t rest = int32_t(due - nilka::os::millis());
        if (frame >= frames && rest > 0)
            nilka::os::sleepMs(uint32_t(rest));
        nilka::os::log("[splash] %d of %d frames, %u ms, late %u ms%s%s\n", frame, int(frames), unsigned(nilka::os::millis() - t0),
                       unsigned(late), err.empty() ? "" : ": ", err.c_str());
    }
};

void task(void*) {
    std::unique_ptr<Player> player(new (std::nothrow) Player);
    if (player)
        player->run();
    player.reset();
    done = true;
}
#endif

} // namespace

void show() {
#ifndef NILKA_SIM
    const Player head;
    if (head.w != nilka::display.width() || head.h != nilka::display.height())
        return; // екран повернуто боком — логотип не вміститься
    scr = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_screen_load(scr);
    if (!nilka::os::startTask("splash", task, nullptr, 6144, 2, 0))
        done = true;
#endif
}

void wait() {
    const uint32_t t0 = nilka::os::millis();
    while (scr && !done && nilka::os::millis() - t0 < MAX_MS)
        nilka::os::sleepMs(10);
}

void hide() {
    if (scr)
        lv_obj_delete_delayed(scr, 600);
    scr = nullptr;
}

} // namespace splash
} // namespace ui

#endif
