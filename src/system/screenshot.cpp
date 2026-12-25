#include "screenshot.h"

#include <nilka.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <atomic>
#include <memory>

#include "notify.h"
#include "sounds.h"
#include "users.h"
#include "screen.h"
#define LODEPNG_NO_COMPILE_CPP // інакше C++-перевантаження в extern "C"
#include "src/libs/lodepng/lodepng.h"

namespace ui {

namespace os = nilka::os;
namespace fs = nilka::fs;

namespace {

// RGB888 -> PNG. Стиснення легке: знімок має бути швидким (типові налаштування lodepng — утричі довше, файл на ~10% менший)
bool encode(const uint8_t* rgb, int w, int h, std::vector<uint8_t>& png) {
    LodePNGState st;
    lodepng_state_init(&st);
    st.info_raw.colortype = LCT_RGB;
    st.info_raw.bitdepth = 8;
    st.info_png.color.colortype = LCT_RGB;
    st.info_png.color.bitdepth = 8;
    st.encoder.auto_convert = 0;
    st.encoder.zlibsettings.windowsize = 1024;
    st.encoder.zlibsettings.nicematch = 32;
    st.encoder.zlibsettings.lazymatching = 0;
    unsigned char* out = nullptr;
    size_t size = 0;
    const bool ok = lodepng_encode(&out, &size, rgb, unsigned(w), unsigned(h), &st) == 0 && out;
    if (ok)
        png.assign(out, out + size);
    lv_free(out);
    lodepng_state_cleanup(&st);
    return ok;
}

bool shoot(std::vector<uint8_t>& png) {
    const int w = screen().w, h = screen().h;
    uint16_t* px = static_cast<uint16_t*>(os::reallocLarge(nullptr, size_t(w) * h * 2));
    uint8_t* rgb = static_cast<uint8_t*>(os::reallocLarge(nullptr, size_t(w) * h * 3));
    const uint32_t t0 = os::millis();
    bool ok = px && rgb && captureScreen(px);
    const uint32_t t1 = os::millis();
    if (ok) {
        for (size_t i = 0, n = size_t(w) * h; i < n; i++) {
            const uint16_t c = px[i];
            rgb[i * 3] = uint8_t((c >> 11) * 255 / 31);
            rgb[i * 3 + 1] = uint8_t((c >> 5 & 63) * 255 / 63);
            rgb[i * 3 + 2] = uint8_t((c & 31) * 255 / 31);
        }
        os::reallocLarge(px, 0);
        px = nullptr;
        ok = encode(rgb, w, h, png);
        os::log("[screenshot] capture %u ms, png %u ms\n", unsigned(t1 - t0), unsigned(os::millis() - t1));
    }
    os::reallocLarge(px, 0);
    os::reallocLarge(rgb, 0);
    return ok;
}

struct Shot {
    std::vector<uint8_t> png;
    bool ok = false;
    os::Signal done;
};

} // namespace

// Завжди на ядрі 0: задача з дробовими числами (Lua) назавжди прив'язується до ядра, де почала, — на ядрі 1 поруч із
// відео чи полотном кодування тривало хвилину.
bool screenshotPng(std::vector<uint8_t>& png) {
    auto s = std::make_shared<Shot>();
    os::startTask("shot", [](void* p) {
        std::shared_ptr<Shot> s = std::move(*static_cast<std::shared_ptr<Shot>*>(p));
        delete static_cast<std::shared_ptr<Shot>*>(p);
        s->ok = shoot(s->png);
        s->done.give();
    }, new std::shared_ptr<Shot>(s), 16 * 1024, 1, 0, true);
    if (!s->done.wait(60000)) // таск не створився
        return false;
    png.swap(s->png);
    return s->ok;
}

std::string screenshot(const std::string& path, std::string* err) {
    auto fail = [err](const char* e) {
        if (err)
            *err = e;
        return std::string();
    };
    if (!users::maySeeScreen(users::current()))
        return fail("permission denied");
    std::string p = path;
    if (p.empty()) {
        if (!fs::mounted(fs::HOME))
            return fail("/home is not mounted");
        const std::string dir = users::dataDir("screenshots", true);
        char name[48];
        if (nilka::timesync::valid()) {
            const time_t t = time(nullptr);
            struct tm tm;
#ifdef _WIN32
            localtime_s(&tm, &t);
#else
            localtime_r(&t, &tm);
#endif
            strftime(name, sizeof(name), "%Y-%m-%d_%H-%M-%S.png", &tm);
            p = fs::join(dir, name);
        } else {
            fs::Entry e;
            for (int i = 1;; i++) {
                snprintf(name, sizeof(name), "shot-%03d.png", i);
                p = fs::join(dir, name);
                if (!fs::stat(p, e))
                    break;
            }
        }
    }
    std::vector<uint8_t> png;
    if (!screenshotPng(png))
        return fail("out of memory");
    FILE* f = fs::open(p, "wb");
    if (!f)
        return fail("can't write file");
    const bool ok = fwrite(png.data(), 1, png.size(), f) == png.size();
    fclose(f);
    if (!ok) {
        fs::remove(p);
        return fail("write error");
    }
    os::log("[screenshot] %s (%u bytes)\n", p.c_str(), unsigned(png.size()));
    return p;
}

void screenshotAsync() {
    static std::atomic<bool> busy{false};
    if (busy.exchange(true))
        return;
    os::startTask("screenshot", [](void*) {
        std::string err;
        const std::string p = screenshot("", &err);
        if (!p.empty())
            sounds::play(sounds::Event::Screenshot);
        notify(p.empty() ? "Screenshot: " + err : LV_SYMBOL_IMAGE " " + fs::basename(p), 2000,
               p.empty() ? NotifyKind::Error : NotifyKind::Silent);
        busy = false;
    }, nullptr, 16 * 1024, 1, -1, true); // рендер LVGL (captureScreen) з -O2 — 6 КБ переповнювались (panic); flash — через runInternal
}

} // namespace ui
