#include "icons.h"

#include <nilka.h>

#include <map>
#include <string.h>

#include "imagecodec.h"

namespace ui {

namespace {

constexpr int MAX_SRC = 512; // більші картинки на іконку не беремо (RGBA цілком у PSRAM)

struct Collect : image::Sink {
    int w = 0, h = 0;
    uint8_t* px = nullptr; // RGBA

    ~Collect() override {
        if (px)
            nilka::os::reallocLarge(px, 0);
    }
    bool begin(int iw, int ih) override {
        if (iw <= 0 || ih <= 0 || iw > MAX_SRC || ih > MAX_SRC)
            return false;
        w = iw;
        h = ih;
        px = static_cast<uint8_t*>(nilka::os::reallocLarge(nullptr, size_t(w) * h * 4));
        if (px)
            memset(px, 0, size_t(w) * h * 4);
        return px != nullptr;
    }
    void block(int x, int y, int bw, int bh, const uint8_t* rgba) override {
        for (int r = 0; r < bh; r++) {
            if (y + r < 0 || y + r >= h)
                continue;
            const int x0 = x < 0 ? 0 : x, x1 = x + bw > w ? w : x + bw;
            if (x1 > x0)
                memcpy(px + (size_t(y + r) * w + x0) * 4, rgba + (size_t(r) * bw + (x0 - x)) * 4, size_t(x1 - x0) * 4);
        }
    }
};

lv_draw_buf_t* load(const std::string& path, int size) {
    size_t n = 0;
    uint8_t* data = image::readFile(path, n);
    if (!data)
        return nullptr;
    Collect c;
    const std::string err = image::decode(data, n, c);
    nilka::os::reallocLarge(data, 0);
    if (!err.empty() || !c.px) {
        nilka::os::log("[icon] %s: %s\n", path.c_str(), err.empty() ? "no memory" : err.c_str());
        return nullptr;
    }
    // Вписати в size x size з пропорціями
    int dw = size, dh = size;
    if (c.w > c.h)
        dh = (c.h * size + c.w / 2) / c.w;
    else
        dw = (c.w * size + c.h / 2) / c.h;
    if (dw < 1)
        dw = 1;
    if (dh < 1)
        dh = 1;
    lv_draw_buf_t* buf = lv_draw_buf_create(uint32_t(dw), uint32_t(dh), LV_COLOR_FORMAT_ARGB8888, 0);
    if (!buf)
        return nullptr;
    // Усереднення по області джерела з вагою альфи (без темних обвідок по краях прозорого)
    for (int y = 0; y < dh; y++) {
        const int sy0 = y * c.h / dh, sy1 = ((y + 1) * c.h + dh - 1) / dh;
        uint8_t* out = static_cast<uint8_t*>(buf->data) + size_t(y) * buf->header.stride;
        for (int x = 0; x < dw; x++) {
            const int sx0 = x * c.w / dw, sx1 = ((x + 1) * c.w + dw - 1) / dw;
            uint32_t r = 0, g = 0, b = 0, a = 0, cnt = 0;
            for (int sy = sy0; sy < sy1; sy++)
                for (int sx = sx0; sx < sx1; sx++) {
                    const uint8_t* p = c.px + (size_t(sy) * c.w + sx) * 4;
                    r += p[0] * p[3];
                    g += p[1] * p[3];
                    b += p[2] * p[3];
                    a += p[3];
                    cnt++;
                }
            uint8_t* o = out + x * 4; // B G R A
            if (a == 0 || cnt == 0) {
                o[0] = o[1] = o[2] = o[3] = 0;
            } else {
                o[0] = uint8_t(b / a);
                o[1] = uint8_t(g / a);
                o[2] = uint8_t(r / a);
                o[3] = uint8_t(a / cnt);
            }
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
    lv_draw_buf_t* b = load(path, size);
    cache[key] = b;
    return b;
}

} // namespace ui
