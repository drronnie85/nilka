#include "icons.h"

#include <nilka.h>

#include <algorithm>
#include <map>
#include <vector>

#include "imagecodec.h"

namespace ui {

namespace {

constexpr int MAX_SRC = 512;

// Зменшує на льоту: у пам'яті — лише суми пікселів готової іконки, а не вся картинка (48x48 RGBA — 9 КБ, та ще й lodepng: без PSRAM
// на це часто не було місця). Усереднення по області джерела з вагою альфи — без темних обвідок по краях прозорого
struct Shrink : image::Sink {
    struct Sum {
        uint32_t r, g, b, a, n;
    };
    const int size;
    int w = 0, h = 0, dw = 0, dh = 0;
    std::vector<Sum> sums;

    explicit Shrink(int s) : size(s) {
    }
    bool begin(int iw, int ih) override {
        if (iw <= 0 || ih <= 0 || iw > MAX_SRC || ih > MAX_SRC)
            return false;
        w = iw;
        h = ih;
        dw = dh = size; // вписати з пропорціями
        if (w > h)
            dh = std::max(1, (h * size + w / 2) / w);
        else
            dw = std::max(1, (w * size + h / 2) / h);
        sums.assign(size_t(dw) * size_t(dh), Sum{});
        return true;
    }
    // Готові пікселі, яких торкається піксель джерела i: [from, to]
    static void span(int i, int src, int dst, int& from, int& to) {
        from = i * dst / src;
        to = std::min(dst - 1, ((i + 1) * dst - 1) / src);
    }
    void block(int x, int y, int bw, int bh, const uint8_t* rgba) override {
        for (int r = std::max(0, -y); r < bh && y + r < h; r++) {
            int y0, y1;
            span(y + r, h, dh, y0, y1);
            for (int c = std::max(0, -x); c < bw && x + c < w; c++) {
                const uint8_t* p = rgba + (size_t(r) * size_t(bw) + size_t(c)) * 4;
                int x0, x1;
                span(x + c, w, dw, x0, x1);
                for (int dy = y0; dy <= y1; dy++)
                    for (int dx = x0; dx <= x1; dx++) {
                        Sum& s = sums[size_t(dy) * size_t(dw) + size_t(dx)];
                        s.r += uint32_t(p[0]) * p[3];
                        s.g += uint32_t(p[1]) * p[3];
                        s.b += uint32_t(p[2]) * p[3];
                        s.a += p[3];
                        s.n++;
                    }
            }
        }
    }
};

// lack — забракло пам'яті: іншим разом може вистачити
lv_draw_buf_t* load(const std::string& path, int size, bool& lack) {
    Shrink c(size);
    std::string err;
    lack = !nilka::os::survive("icon", [&] {
        if (NILKA_LITE) {
            err = image::decodeFile(path, "/tmp/.icon.tmp", c);
            return;
        }
        size_t n = 0;
        uint8_t* data = image::readFile(path, n);
        err = data ? image::decode(data, n, c) : "can't read";
        nilka::os::reallocLarge(data, 0);
    });
    if (!lack && !err.empty())
        nilka::os::log("[icon] %s: %s\n", path.c_str(), err.c_str());
    if (lack || !err.empty() || c.sums.empty())
        return nullptr;
    lv_draw_buf_t* buf = lv_draw_buf_create(uint32_t(c.dw), uint32_t(c.dh), LV_COLOR_FORMAT_ARGB8888, 0);
    lack = !buf;
    if (!buf)
        return nullptr;
    for (int y = 0; y < c.dh; y++) {
        uint8_t* o = static_cast<uint8_t*>(buf->data) + size_t(y) * buf->header.stride; // B G R A
        for (int x = 0; x < c.dw; x++, o += 4) {
            const Shrink::Sum& s = c.sums[size_t(y) * size_t(c.dw) + size_t(x)];
            const uint32_t a = s.a ? s.a : 1;
            o[0] = uint8_t(s.b / a);
            o[1] = uint8_t(s.g / a);
            o[2] = uint8_t(s.r / a);
            o[3] = uint8_t(s.a / (s.n ? s.n : 1));
        }
    }
    return buf;
}

} // namespace

const lv_draw_buf_t* iconImage(const std::string& path, int size) {
    static std::map<std::string, lv_draw_buf_t*> cache;
    if (size < 4)
        size = 4;
    // Розмір файлу в ключі — змінену картинку буде перечитано
    nilka::fs::Entry st{};
    nilka::fs::stat(path, st);
    const std::string key = path + "#" + std::to_string(size) + "#" + std::to_string(st.size);
    const auto it = cache.find(key);
    if (it != cache.end())
        return it->second;
    bool lack = false;
    lv_draw_buf_t* b = load(path, size, lack);
    if (!lack)
        cache[key] = b;
    return b;
}

} // namespace ui
