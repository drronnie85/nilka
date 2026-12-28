#include "imagecodec.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

#include <filesystem.h>
#include <lvgl.h>
#include <os.h>

#include "system/shell/gzstream.h"

#define LODEPNG_NO_COMPILE_CPP // інакше C++-перевантаження в extern "C"
#include "src/libs/lodepng/lodepng.h"
#include "src/libs/tjpgd/tjpgd.h"

namespace ui {
namespace image {

namespace {

uint32_t le32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

uint32_t be32(const uint8_t* p) {
    return uint32_t(p[3]) | uint32_t(p[2]) << 8 | uint32_t(p[1]) << 16 | uint32_t(p[0]) << 24;
}

// Компонента за маскою -> 0..255
uint8_t channel(uint32_t v, uint32_t mask) {
    if (!mask)
        return 0;
    int shift = 0;
    while (!(mask & (1u << shift)))
        shift++;
    const uint32_t m = mask >> shift;
    return uint8_t(((v & mask) >> shift) * 255 / m);
}

bool isBmp(const uint8_t* d, size_t n) {
    return n >= 54 && d[0] == 'B' && d[1] == 'M';
}
bool isPng(const uint8_t* d, size_t n) {
    return n >= 24 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8);
}
bool isJpeg(const uint8_t* d, size_t n) {
    return n >= 4 && d[0] == 0xFF && d[1] == 0xD8;
}

// d — початок файлу (head байт: заголовок і палітра), n — розмір усього, rowAt(зсув, довжина) — рядок пікселів або nullptr
std::string decodeBmp(const uint8_t* d, size_t head, size_t n, const std::function<const uint8_t*(size_t, size_t)>& rowAt, Sink& sink) {
    const uint32_t off = le32(d + 10), hs = le32(d + 14);
    const int32_t w = int32_t(le32(d + 18));
    int32_t h = int32_t(le32(d + 22));
    const int bpp = d[28] | d[29] << 8;
    const uint32_t comp = le32(d + 30);
    const bool topDown = h < 0;
    if (topDown)
        h = -h;
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192)
        return "bad size";
    if (comp != 0 && comp != 3)
        return "compressed BMP is not supported";
    uint32_t rm, gm, bm, am = 0;
    if (bpp == 16) {
        rm = 0x7C00, gm = 0x03E0, bm = 0x001F; // 555
    } else {
        rm = 0xFF0000, gm = 0xFF00, bm = 0xFF;
    }
    if (comp == 3 && head >= 14 + 40 + 12) {
        rm = le32(d + 54), gm = le32(d + 58), bm = le32(d + 62);
        if (hs >= 56 && head >= 70)
            am = le32(d + 66);
    }
    if (bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)
        return "unsupported bits per pixel";
    const size_t stride = (size_t(w) * bpp + 31) / 32 * 4;
    if (off + stride * h > n)
        return "truncated BMP";
    if (hs > head || 14 + hs > head)
        return "bad header";
    const uint8_t* pal = d + 14 + hs;
    const size_t colors = (std::min<size_t>(head, off) - std::min<size_t>(head, std::min<size_t>(off, 14 + hs))) / 4; // буває менше за 256
    if (!sink.begin(w, h))
        return "image too big";
    uint8_t* row = static_cast<uint8_t*>(malloc(size_t(w) * 4));
    if (!row)
        return "out of memory";
    for (int32_t i = 0; i < h; i++) {
        const int32_t y = topDown ? i : h - 1 - i;
        const uint8_t* src = rowAt(off + stride * size_t(i), stride);
        if (!src) {
            free(row);
            return "read error";
        }
        for (int32_t x = 0; x < w; x++) {
            uint8_t* o = row + x * 4;
            o[3] = 255;
            if (bpp == 8) {
                static const uint8_t BLACK[4] = {};
                const uint8_t* e = src[x] < colors ? pal + size_t(src[x]) * 4 : BLACK;
                o[0] = e[2], o[1] = e[1], o[2] = e[0];
            } else if (bpp == 24) {
                const uint8_t* p = src + x * 3;
                o[0] = p[2], o[1] = p[1], o[2] = p[0];
            } else {
                const uint32_t v = bpp == 16 ? uint32_t(src[x * 2] | src[x * 2 + 1] << 8) : le32(src + x * 4);
                o[0] = channel(v, rm), o[1] = channel(v, gm), o[2] = channel(v, bm);
                if (am)
                    o[3] = channel(v, am);
            }
        }
        sink.block(0, y, w, 1, row);
    }
    free(row);
    return "";
}

std::string decodePng(const uint8_t* d, size_t n, Sink& sink) {
    int w, h;
    if (!size(d, n, w, h))
        return "bad PNG";
    if (size_t(w) * size_t(h) > 3000000)
        return "PNG too big (max ~3 Mpx)"; // декодується цілком: 4 байти на піксель
    if (!sink.begin(w, h))
        return "image too big";
    // lodepng у складі LVGL повертає не пікселі, а lv_draw_buf_t (байти — R, G, B, A)
    unsigned char* out = nullptr;
    unsigned uw = 0, uh = 0;
    const unsigned err = lodepng_decode32(&out, &uw, &uh, d, n);
    lv_draw_buf_t* buf = reinterpret_cast<lv_draw_buf_t*>(out);
    if (err || !buf) {
        if (buf)
            lv_draw_buf_destroy(buf);
        return err ? lodepng_error_text(err) : "PNG decode error";
    }
    const uint8_t* px = buf->data;
    const size_t stride = buf->header.stride ? buf->header.stride : size_t(uw) * 4;
    for (unsigned y = 0; y < uh; y++) // рядок за рядком: stride може бути більшим за w*4
        sink.block(0, int(y), int(uw), 1, px + size_t(y) * stride);
    lv_draw_buf_destroy(buf);
    return "";
}

struct JpegIn {
    const uint8_t* d; // nullptr — з файлу f
    size_t n, pos;
    FILE* f;
    Sink* sink;
    uint8_t* rgba;
};

size_t jpegRead(JDEC* jd, uint8_t* buf, size_t len) {
    JpegIn* in = static_cast<JpegIn*>(jd->device);
    if (in->f)
        return buf ? fread(buf, 1, len, in->f) : fseek(in->f, long(len), SEEK_CUR) == 0 ? len : 0;
    const size_t left = in->n - in->pos;
    if (len > left)
        len = left;
    if (buf)
        memcpy(buf, in->d + in->pos, len);
    in->pos += len;
    return len;
}

int jpegOut(JDEC* jd, void* bitmap, JRECT* r) {
    JpegIn* in = static_cast<JpegIn*>(jd->device);
    const int w = r->right - r->left + 1, h = r->bottom - r->top + 1;
    const uint8_t* s = static_cast<const uint8_t*>(bitmap); // JD_FORMAT 0; у LVGL-версії порядок байтів B, G, R
    for (int i = 0; i < w * h; i++) {
        in->rgba[i * 4] = s[i * 3 + 2];
        in->rgba[i * 4 + 1] = s[i * 3 + 1];
        in->rgba[i * 4 + 2] = s[i * 3];
        in->rgba[i * 4 + 3] = 255;
    }
    in->sink->block(r->left, r->top, w, h, in->rgba);
    return in->sink->cancelled() ? 0 : 1;
}

std::string decodeJpeg(const uint8_t* d, size_t n, FILE* f, Sink& sink) {
    constexpr size_t POOL = 8192;
    void* pool = malloc(POOL);
    JDEC* jd = static_cast<JDEC*>(malloc(sizeof(JDEC)));
    uint8_t* rgba = static_cast<uint8_t*>(malloc(16 * 16 * 4)); // MCU — до 16x16
    std::string err;
    JpegIn in{d, n, 0, f, &sink, rgba};
    if (!pool || !jd || !rgba) {
        err = "out of memory";
    } else {
        JRESULT res = jd_prepare(jd, jpegRead, pool, POOL, &in);
        if (res == JDR_FMT3)
            err = "progressive JPEG is not supported";
        else if (res != JDR_OK)
            err = "bad JPEG (" + std::to_string(int(res)) + ")";
        else if (!sink.begin(jd->width, jd->height))
            err = "image too big";
        else if ((res = jd_decomp(jd, jpegOut, 0)) != JDR_OK)
            err = "JPEG decode error (" + std::to_string(int(res)) + ")";
    }
    free(rgba);
    free(jd);
    free(pool);
    return err;
}

} // namespace

bool size(const uint8_t* d, size_t n, int& w, int& h) {
    if (isBmp(d, n)) {
        w = int32_t(le32(d + 18));
        h = int32_t(le32(d + 22));
        if (h < 0)
            h = -h;
        return w > 0 && h > 0;
    }
    if (isPng(d, n)) {
        w = int(be32(d + 16));
        h = int(be32(d + 20));
        return w > 0 && h > 0;
    }
    if (isJpeg(d, n)) {
        // маркери SOFn
        size_t i = 2;
        while (i + 9 < n) {
            if (d[i] != 0xFF) {
                i++;
                continue;
            }
            const uint8_t m = d[i + 1];
            if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7) || m == 0xFF) {
                i += m == 0xFF ? 1 : 2;
                continue;
            }
            const size_t len = size_t(d[i + 2]) << 8 | d[i + 3];
            if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
                h = d[i + 5] << 8 | d[i + 6];
                w = d[i + 7] << 8 | d[i + 8];
                return w > 0 && h > 0;
            }
            i += 2 + len;
        }
    }
    return false;
}

std::string decode(const uint8_t* d, size_t n, Sink& sink) {
    if (!d)
        return "no data";
    if (isBmp(d, n))
        return decodeBmp(d, n, n, [d](size_t pos, size_t) { return d + pos; }, sink);
    if (isPng(d, n))
        return decodePng(d, n, sink);
    if (isJpeg(d, n))
        return decodeJpeg(d, n, nullptr, sink);
    return "unknown image format";
}

namespace {
std::string extOf(const std::string& path) {
    const size_t dot = path.rfind('.');
    if (dot == std::string::npos || path.find('/', dot) != std::string::npos)
        return "";
    std::string e = path.substr(dot + 1);
    for (char& c : e)
        c = char(tolower(static_cast<unsigned char>(c)));
    return e;
}
} // namespace

bool isImagePath(const std::string& path) {
    const std::string e = extOf(path);
    return e == "bmp" || e == "png" || e == "jpg" || e == "jpeg";
}

bool isGifPath(const std::string& path) {
    return extOf(path) == "gif";
}

bool isVideoPath(const std::string& path) {
    const std::string e = extOf(path);
    return e == "mjpeg" || e == "mjpg";
}

bool bmpSize(const std::string& path, int& w, int& h) {
    FILE* f = nilka::fs::open(path, "rb");
    if (!f)
        return false;
    uint8_t d[54];
    const bool ok = fread(d, 1, sizeof(d), f) == sizeof(d) && isBmp(d, sizeof(d));
    fclose(f);
    return ok && size(d, sizeof(d), w, h);
}

std::string decodeBmpFile(const std::string& path, Sink& sink) {
    FILE* f = nilka::fs::open(path, "rb");
    if (!f)
        return "can't read";
    fseek(f, 0, SEEK_END);
    const size_t n = size_t(ftell(f));
    fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> head(54), row;
    std::string err;
    if (fread(head.data(), 1, 54, f) != 54) {
        err = "truncated BMP";
    } else {
        const size_t off = le32(&head[10]), want = off > 54 && off <= 4096 && off <= n ? off : 54;
        head.resize(want);
        if (want > 54 && fread(&head[54], 1, want - 54, f) != want - 54)
            err = "read error";
        size_t at = want;
        if (err.empty())
            err = decodeBmp(head.data(), head.size(), n, [&](size_t pos, size_t len) -> const uint8_t* {
                row.resize(len);
                if (pos != at)
                    fseek(f, long(pos), SEEK_SET);
                at = pos + len;
                return fread(row.data(), 1, len, f) == len ? row.data() : nullptr;
            }, sink);
    }
    fclose(f);
    return err;
}

uint8_t* readFile(const std::string& path, size_t& n) {
    FILE* f = nilka::fs::open(path, "rb");
    if (!f)
        return nullptr;
    fseek(f, 0, SEEK_END);
    n = size_t(ftell(f));
    fseek(f, 0, SEEK_SET);
    uint8_t* d = static_cast<uint8_t*>(nilka::os::reallocLarge(nullptr, n ? n : 1));
    if (d && fread(d, 1, n, f) != n) {
        nilka::os::reallocLarge(d, 0);
        d = nullptr;
    }
    fclose(f);
    return d;
}

namespace {
// PNG рядок за рядком (RGBA): begin(w, h), row(y, rgba) — false зупиняє. tmp — розпакований потік, наприкінці прибирається
std::string pngRows(const std::string& src, const std::string& tmp, const std::function<bool(uint32_t, uint32_t)>& begin,
                    const std::function<bool(uint32_t, const uint8_t*)>& onRow) {
    struct Files { // закриває й прибирає за будь-якого виходу
        FILE *in = nullptr, *mid = nullptr;
        std::string tmp;
        ~Files() {
            for (FILE* f : {in, mid})
                if (f)
                    fclose(f);
            if (mid)
                nilka::fs::remove(tmp);
        }
    } f;
    f.tmp = tmp;
    uint8_t head[33], pal[256][3] = {};
    f.in = nilka::fs::open(src, "rb");
    if (!f.in || fread(head, 1, sizeof(head), f.in) != sizeof(head) || !isPng(head, sizeof(head)))
        return "not a PNG";
    const uint32_t w = be32(head + 16), h = be32(head + 20);
    const uint8_t depth = head[24], type = head[25];
    const uint32_t channels = type == 2 ? 3 : type == 4 ? 2 : type == 6 ? 4 : 1;
    if (!w || !h || w > 4096 || h > 4096 || depth > 8 || head[28] || (type != 0 && type != 2 && type != 3 && type != 4 && type != 6))
        return "unsupported PNG";
    const size_t bpp = std::max<size_t>(1, channels * depth / 8), stride = (size_t(w) * channels * depth + 7) / 8;

    // Частини IDAT — один потік zlib; палітра йде раніше за них
    uint32_t left = 0;
    bool end = false;
    const auto nextData = [&]() {
        while (!left && !end) {
            uint8_t c[12];
            if (fread(c, 1, 8, f.in) != 8) {
                end = true;
                break;
            }
            const uint32_t n = be32(c);
            if (!memcmp(c + 4, "IDAT", 4)) {
                left = n;
                if (!n)
                    fseek(f.in, 4, SEEK_CUR);
            } else if (!memcmp(c + 4, "PLTE", 4) && n <= sizeof(pal)) {
                end = fread(pal, 1, n, f.in) != n || fseek(f.in, 4, SEEK_CUR) != 0;
            } else if (!memcmp(c + 4, "IEND", 4)) {
                end = true;
            } else {
                end = n > 0x7FFFFFF0u || fseek(f.in, long(n + 4), SEEK_CUR) != 0;
            }
        }
        return left > 0;
    };
    const auto read = [&](uint8_t* d, size_t n) -> size_t {
        if (!nextData())
            return 0;
        n = fread(d, 1, std::min<size_t>(n, left), f.in);
        left = n ? left - uint32_t(n) : 0;
        end = end || !n;
        if (!left)
            fseek(f.in, 4, SEEK_CUR); // CRC
        return n;
    };
    uint8_t zlib[2];
    if (read(zlib, 1) != 1 || read(zlib + 1, 1) != 1 || (zlib[0] & 15) != 8)
        return "bad PNG";

    // Спершу — розпаковані рядки з фільтрами як є: з цього файлу inflate бере й давні сторінки вікна
    f.mid = nilka::fs::open(f.tmp, "w+b");
    if (!f.mid)
        return "can't write " + f.tmp;
    const size_t total = (stride + 1) * h;
    size_t got = 0;
    std::string err;
    const bool ok = gz::inflate(
        read,
        [&](const uint8_t* d, size_t n) {
            n = std::min(n, total - got);
            got += n;
            return fwrite(d, 1, n, f.mid) == n;
        },
        err, total,
        [&](size_t pos, uint8_t* d, size_t n) {
            const bool r = fseek(f.mid, long(pos), SEEK_SET) == 0 && fread(d, 1, n, f.mid) == n;
            return fseek(f.mid, 0, SEEK_END) == 0 && r;
        });
    if (!ok || got != total)
        return !err.empty() ? err : ok ? "bad PNG" : "write failed";

    std::vector<uint8_t> row(stride + 1), prev(stride + 1), line(size_t(w) * 4);
    if (fseek(f.mid, 0, SEEK_SET) != 0)
        return "read failed";
    if (!begin(w, h))
        return "image too big";
    for (uint32_t y = 0; y < h; y++) {
        if (fread(row.data(), 1, stride + 1, f.mid) != stride + 1)
            return "read failed";
        uint8_t *d = &row[1], *up = &prev[1];
        for (size_t i = 0; i < stride; i++) {
            const int a = i >= bpp ? d[i - bpp] : 0, b = up[i], c = i >= bpp ? up[i - bpp] : 0;
            int add = 0;
            switch (row[0]) {
                case 1: add = a; break;
                case 2: add = b; break;
                case 3: add = (a + b) / 2; break;
                case 4: {
                    const int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
                    add = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                    break;
                }
                default: break;
            }
            d[i] = uint8_t(d[i] + add);
        }
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t* s = d + size_t(x) * channels;
            uint8_t* v = &line[size_t(x) * 4];
            v[3] = type == 6 ? s[3] : type == 4 ? s[1] : 255;
            if (type == 2 || type == 6) {
                memcpy(v, s, 3);
            } else {
                uint8_t g = *s;
                if (depth < 8) {
                    g = uint8_t(d[size_t(x) * depth / 8] >> (8 - depth - (x * depth) % 8) & ((1 << depth) - 1));
                    if (type == 0)
                        g = uint8_t(g * 255 / ((1 << depth) - 1));
                }
                if (type == 3)
                    memcpy(v, pal[g], 3);
                else
                    memset(v, g, 3);
            }
        }
        if (!onRow(y, line.data()))
            return "write failed";
        row.swap(prev);
    }
    return "";
}
} // namespace

std::string unpackPng(const std::string& src, const std::string& dst) {
    FILE* out = nullptr;
    uint32_t width = 0;
    std::string err = pngRows(
        src, dst + ".tmp",
        [&](uint32_t w, uint32_t h) {
            out = nilka::fs::open(dst, "wb");
            RawHead rh;
            memcpy(rh.magic, RAW_MAGIC, 4);
            rh.w = uint16_t(w);
            rh.h = uint16_t(h);
            width = w;
            return out && fwrite(&rh, 1, sizeof(rh), out) == sizeof(rh);
        },
        [&](uint32_t, const uint8_t* p) {
            uint8_t line[256];
            for (uint32_t x = 0; x < width;) {
                uint32_t n = 0;
                for (; n < sizeof(line) && x < width; n++, x++, p += 4)
                    line[n] = uint8_t((p[0] & 0xE0) | (p[1] & 0xE0) >> 3 | p[2] >> 6);
                if (fwrite(line, 1, n, out) != n)
                    return false;
            }
            return true;
        });
    if (out && fclose(out) != 0 && err.empty())
        err = "write failed";
    if (out && !err.empty())
        nilka::fs::remove(dst);
    return err;
}

std::string decodeFile(const std::string& path, const std::string& tmp, Sink& sink) {
    FILE* f = nilka::fs::open(path, "rb");
    if (!f)
        return "can't read";
    uint8_t head[54] = {};
    const size_t n = fread(head, 1, sizeof(head), f);
    if (isJpeg(head, n)) {
        fseek(f, 0, SEEK_SET);
        std::string err;
        try {
            err = decodeJpeg(nullptr, 0, f, sink);
        } catch (...) {
            fclose(f);
            throw;
        }
        fclose(f);
        return err;
    }
    fclose(f);
    if (isBmp(head, n))
        return decodeBmpFile(path, sink);
    if (isPng(head, n)) {
        uint32_t width = 0;
        return pngRows(
            path, tmp, [&](uint32_t w, uint32_t h) { return width = w, sink.begin(int(w), int(h)); },
            [&](uint32_t y, const uint8_t* p) { return sink.block(0, int(y), int(width), 1, p), !sink.cancelled(); });
    }
    return "unknown image format";
}

} // namespace image
} // namespace ui
