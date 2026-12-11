#include "jpegframe.h"

#include <nilka.h>

#include <string.h>

#ifdef NILKA_SIM
#include "system/imagecodec.h"
#else
#include "esp_jpeg_dec.h"
#endif

namespace ui {

JpegFrameDecoder::~JpegFrameDecoder() {
    nilka::os::freeFrame(tmp);
}

void JpegFrameDecoder::fit(const uint16_t* src, uint16_t* out, int outW, int outH) {
    // Вписати зі збереженням пропорцій
    int w, h;
    if (int64_t(srcW) * outH > int64_t(srcH) * outW) {
        w = outW;
        h = int(int64_t(srcH) * outW / srcW);
    } else {
        h = outH;
        w = int(int64_t(srcW) * outH / srcH);
    }
    if (w < 1)
        w = 1;
    if (h < 1)
        h = 1;
    const int x0 = (outW - w) / 2, y0 = (outH - h) / 2;
    if (lastW != srcW || lastH != srcH) { // поля чорні (кадри одного розміру — один раз)
        memset(out, 0, size_t(outW) * outH * 2);
        lastW = srcW;
        lastH = srcH;
    }
    for (int y = 0; y < h; y++) {
        const uint16_t* s = src + size_t(int64_t(y) * srcH / h) * srcW;
        uint16_t* d = out + size_t(y0 + y) * outW + x0;
        for (int x = 0; x < w; x++)
            d[x] = s[int64_t(x) * srcW / w];
    }
}

#ifdef NILKA_SIM

namespace {
struct Sink565 : image::Sink {
    uint16_t* px = nullptr;
    int w = 0;
    JpegFrameDecoder* self;
    uint16_t*& tmp;
    size_t& tmpSize;
    Sink565(JpegFrameDecoder* s, uint16_t*& t, size_t& ts) : self(s), tmp(t), tmpSize(ts) {
    }
    bool begin(int bw, int bh) override {
        self->srcW = bw;
        self->srcH = bh;
        const size_t need = size_t(bw) * bh * 2;
        if (need > tmpSize) {
            nilka::os::freeFrame(tmp);
            tmp = static_cast<uint16_t*>(nilka::os::allocFrame(need));
            tmpSize = tmp ? need : 0;
        }
        px = tmp;
        w = bw;
        return px != nullptr;
    }
    void block(int x0, int y0, int bw, int bh, const uint8_t* rgba) override {
        for (int y = 0; y < bh; y++)
            for (int x = 0; x < bw; x++) {
                const uint8_t* p = rgba + (size_t(y) * bw + x) * 4;
                const uint16_t c = uint16_t(((p[0] & 0xF8) << 8) | ((p[1] & 0xFC) << 3) | (p[2] >> 3));
                px[size_t(y0 + y) * w + x0 + x] = uint16_t((c >> 8) | (c << 8)); // порядок панелі
            }
    }
};
} // namespace

bool JpegFrameDecoder::decode(const uint8_t* data, size_t n, uint16_t* out, int outW, int outH) {
    Sink565 sink(this, tmp, tmpSize);
    const std::string err = image::decode(data, n, sink);
    if (!sink.px)
        return false;
    fit(tmp, out, outW, outH);
    return err.empty();
}

#else

bool JpegFrameDecoder::decode(const uint8_t* data, size_t n, uint16_t* out, int outW, int outH) {
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_BE; // старший байт першим — як чекає панель
    jpeg_dec_handle_t dec = nullptr;
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK)
        return false;
    jpeg_dec_io_t io = {};
    io.inbuf = const_cast<uint8_t*>(data);
    io.inbuf_len = int(n);
    jpeg_dec_header_info_t info = {};
    bool ok = jpeg_dec_parse_header(dec, &io, &info) == JPEG_ERR_OK && info.width > 0 && info.height > 0;
    if (ok) {
        srcW = info.width;
        srcH = info.height;
        int len = 0;
        ok = jpeg_dec_get_outbuf_len(dec, &len) == JPEG_ERR_OK && len > 0;
        const bool same = srcW == outW && srcH == outH;
        if (ok && !same && size_t(len) > tmpSize) {
            nilka::os::freeFrame(tmp);
            tmp = static_cast<uint16_t*>(nilka::os::allocFrame(size_t(len)));
            tmpSize = tmp ? size_t(len) : 0;
            ok = tmp != nullptr;
        }
        if (ok) {
            io.outbuf = reinterpret_cast<uint8_t*>(same ? out : tmp);
            ok = jpeg_dec_process(dec, &io) == JPEG_ERR_OK;
            if (ok && !same)
                fit(tmp, out, outW, outH);
        }
    }
    jpeg_dec_close(dec);
    return ok;
}

#endif

} // namespace ui
