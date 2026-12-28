#include "screenshot.h"

#include <nilka.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <atomic>
#include <functional>
#include <memory>

#include "notify.h"
#include "sounds.h"
#include "ui.h"
#include "users.h"
#include "screen.h"
#define LODEPNG_NO_COMPILE_CPP // інакше C++-перевантаження в extern "C"
#include "src/libs/lodepng/lodepng.h"

namespace ui {

namespace os = nilka::os;
namespace fs = nilka::fs;

namespace {

using Sink = std::function<bool(const uint8_t*, size_t)>;

#if NILKA_LITE
// Кадр і lodepng — це 160 КБ, яких тут немає. Рядок кодується одразу, як LVGL його намалював: фільтр Up або Sub (що дасть
// більше нулів), далі deflate зі сталими кодами й повторами лише на відстань 1. ~2.5 КБ пам'яті, знімок меню — кілька КБ.
class PngStream {
public:
    PngStream(Sink sink, int w, int h) : sink(std::move(sink)), prev(size_t(w) * 3), row(size_t(w) * 3), up(size_t(w) * 3), sub(size_t(w) * 3) {
        static const uint8_t SIGN[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
        ok = this->sink(SIGN, sizeof(SIGN));
        uint8_t hdr[13] = {0, 0, uint8_t(w >> 8), uint8_t(w), 0, 0, uint8_t(h >> 8), uint8_t(h), 8, 2, 0, 0, 0};
        chunk("IHDR", hdr, sizeof(hdr));
        byte(0x78);
        byte(0x01);
        bits(1, 1); // останній блок
        bits(1, 2); // сталі коди
    }
    void line(const uint16_t* px) {
        size_t upCost = 0, subCost = 0;
        for (size_t i = 0; i < row.size(); i++) {
            const uint16_t c = px[i / 3];
            row[i] = i % 3 == 0 ? uint8_t((c >> 11) * 255 / 31) : i % 3 == 1 ? uint8_t((c >> 5 & 63) * 255 / 63) : uint8_t((c & 31) * 255 / 31);
            up[i] = uint8_t(row[i] - prev[i]);
            sub[i] = uint8_t(row[i] - (i >= 3 ? row[i - 3] : 0));
            upCost += up[i] != 0;
            subCost += sub[i] != 0;
        }
        const bool useUp = upCost <= subCost;
        put(useUp ? 2 : 1);
        for (const uint8_t b : useUp ? up : sub)
            put(b);
        prev.swap(row);
    }
    bool finish() {
        flushRun();
        bits(0, 7); // кінець блока
        if (nbits)
            bits(0, 8 - nbits);
        const uint32_t sum = (s2 << 16) | s1;
        for (int i = 3; i >= 0; i--)
            byte(uint8_t(sum >> (i * 8)));
        chunk("IDAT", buf, len);
        chunk("IEND", nullptr, 0);
        return ok;
    }

private:
    void chunk(const char* type, const uint8_t* d, size_t n) {
        uint8_t h[8] = {uint8_t(n >> 24), uint8_t(n >> 16), uint8_t(n >> 8), uint8_t(n)};
        memcpy(h + 4, type, 4);
        uint32_t c = nilka::crypto::crc32(h + 4, 4);
        if (n)
            c = nilka::crypto::crc32(d, n, c);
        const uint8_t t[4] = {uint8_t(c >> 24), uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)};
        ok = ok && sink(h, 8) && (!n || sink(d, n)) && sink(t, 4);
    }
    void byte(uint8_t b) {
        buf[len++] = b;
        if (len == sizeof(buf)) {
            chunk("IDAT", buf, len);
            len = 0;
        }
    }
    void bits(uint32_t v, int n) { // молодшим бітом уперед
        acc |= v << nbits;
        for (nbits += n; nbits >= 8; nbits -= 8, acc >>= 8)
            byte(uint8_t(acc));
    }
    void code(uint32_t v, int n) { // коди Гаффмана — старшим уперед
        uint32_t r = 0;
        for (int i = 0; i < n; i++)
            r |= (v >> i & 1) << (n - 1 - i);
        bits(r, n);
    }
    void symbol(int s) {
        if (s < 144)
            code(0x30 + s, 8);
        else if (s < 256)
            code(0x190 + s - 144, 9);
        else if (s < 280)
            code(s - 256, 7);
        else
            code(0xC0 + s - 280, 8);
    }
    void put(uint8_t b) {
        s1 = (s1 + b) % 65521;
        s2 = (s2 + s1) % 65521;
        if (b == last) {
            if (++run == 258)
                flushRun();
            return;
        }
        flushRun();
        symbol(b);
        last = b;
    }
    void flushRun() { // ще run разів останній байт
        if (run && run < 3)
            for (int i = 0; i < run; i++)
                symbol(last);
        else if (run == 258) {
            symbol(285);
            code(0, 5);
        } else if (run) {
            int e = 0; // додаткові біти довжини (RFC 1951, 3.2.5)
            const int l = run - 3;
            while (l >> (e + 3))
                e++;
            symbol(e == 0 ? 257 + l : 257 + 4 * e + (l >> e));
            if (e)
                bits(uint32_t(l & ((1 << e) - 1)), e);
            code(0, 5);
        }
        run = 0;
    }

    Sink sink;
    std::vector<uint8_t> prev, row, up, sub;
    uint8_t buf[512];
    size_t len = 0;
    uint32_t acc = 0, s1 = 1, s2 = 0;
    int nbits = 0, run = 0, last = -1;
    bool ok = true;
};

bool shoot(const Sink& sink) {
    const uint32_t t0 = os::millis();
    PngStream png(sink, screen().w, screen().h);
    int lines = 0;
    const bool ok = captureScreen([&](int, const uint16_t* px) {
        png.line(px);
        lines++;
    });
    const bool done = png.finish() && ok && lines == screen().h;
    os::log("[screenshot] %u ms\n", unsigned(os::millis() - t0));
    return done;
}
#else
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

bool shoot(const Sink& sink) {
    std::vector<uint8_t> png;
    const int w = screen().w, h = screen().h;
    uint16_t* px = static_cast<uint16_t*>(os::reallocLarge(nullptr, size_t(w) * h * 2));
    uint8_t* rgb = static_cast<uint8_t*>(os::reallocLarge(nullptr, size_t(w) * h * 3));
    const uint32_t t0 = os::millis();
    bool ok = px && rgb && captureScreen([px, w](int y, const uint16_t* s) { memcpy(px + size_t(y) * w, s, size_t(w) * 2); });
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
    return ok && sink(png.data(), png.size());
}
#endif

struct Shot {
    Sink sink;
    bool ok = false;
    os::Signal done;
};

} // namespace

#if NILKA_LITE
static std::atomic<bool> shotWanted{false}, frameHeld{false};

void frameDone() {
    if (!shotWanted)
        return;
    frameHeld = true;
    for (const uint32_t t0 = os::millis(); shotWanted && os::millis() - t0 < 3000;)
        os::sleepMs(5);
    frameHeld = false;
}
#endif

// Завжди на ядрі 0: задача з дробовими числами (Lua) назавжди прив'язується до ядра, де почала, — на ядрі 1 поруч із
// відео чи полотном кодування тривало хвилину.
static bool shootTo(Sink sink) {
#if NILKA_LITE
    // Малює таск lvgl: ще один стек на 10 КБ часто вже не влазить, а стек команди малювання зі значками переповнювало
    if (os::stackLeft() < 1024)
        return false;
    auto job = std::make_shared<Shot>();
    job->sink = std::move(sink);
    shotWanted = true; // кадр полотна — цілий; 300 мс без кадру — полотна нема або знімає сам скрипт
    for (const uint32_t t0 = os::millis(); !frameHeld && os::millis() - t0 < 300;)
        os::sleepMs(5);
    ui::post([job, uid = os::uid(), tag = os::appTag()] {
        const int uid0 = os::uid(), tag0 = os::appTag();
        os::setUid(uid); // файл — від імені того, хто просив
        os::setAppTag(tag);
        os::survive("screenshot", [&] { job->ok = shoot(job->sink); });
        os::setUid(uid0);
        os::setAppTag(tag0);
        job->done.give();
    });
    job->done.wait(UINT32_MAX);
    shotWanted = false;
    return job->ok;
#else
    auto s = std::make_shared<Shot>();
    s->sink = std::move(sink);
    if (!os::startTask("shot", [](void* p) {
            std::shared_ptr<Shot> s = std::move(*static_cast<std::shared_ptr<Shot>*>(p));
            delete static_cast<std::shared_ptr<Shot>*>(p);
            s->ok = shoot(s->sink);
            s->done.give();
        }, new std::shared_ptr<Shot>(s), 16 * 1024, 1, 0, true))
        return false;
    s->done.wait(UINT32_MAX);
    return s->ok;
#endif
}

bool screenshotPng(std::vector<uint8_t>& png) {
    return shootTo([&png](const uint8_t* d, size_t n) {
        png.insert(png.end(), d, d + n);
        return true;
    });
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
    FILE* f = nullptr; // відкривається з першими байтами: не вистачило пам'яті — старий файл цілий
    size_t size = 0;
    bool written = true;
    const bool ok = shootTo([&](const uint8_t* d, size_t n) {
        if (!f && !(f = fs::open(p, "wb")))
            return written = false;
        size += n;
        return written = fwrite(d, 1, n, f) == n;
    });
    if (f)
        fclose(f);
    if (!ok) {
        if (!f)
            return fail(written ? "out of memory" : "can't write file");
        fs::remove(p);
        return fail("write error");
    }
    os::log("[screenshot] %s (%u bytes)\n", p.c_str(), unsigned(size));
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
