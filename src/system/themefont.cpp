#include "themefont.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include <nilka.h>

namespace fs = nilka::fs;

namespace ui {
namespace theme {

namespace {

constexpr size_t MAX_FILE = 256 * 1024;

#pragma pack(push, 1)
struct Header {
    char magic[4]; // "NFNT"
    uint8_t version, bpp, size, zero;
    int16_t ascent, descent;
    uint16_t count, zero2;
};
struct Glyph {
    uint32_t code;
    uint16_t advance; // 1/16 px
    int8_t left, bottom;
    uint8_t w, h;
    uint16_t zero;
    uint32_t offset;
};
#pragma pack(pop)
static_assert(sizeof(Header) == 16 && sizeof(Glyph) == 16, "font file layout");

struct Font {
    std::string path;
    uint8_t* data = nullptr;
    size_t size = 0;
    lv_font_t lv{};
    const Header& head() const {
        return *reinterpret_cast<const Header*>(data);
    }
    const Glyph* glyphs() const {
        return reinterpret_cast<const Glyph*>(data + sizeof(Header));
    }
    const uint8_t* bitmaps() const {
        return data + sizeof(Header) + head().count * sizeof(Glyph);
    }
};

size_t rowBytes(const Glyph& g, int bpp) {
    return (size_t(g.w) * size_t(bpp) + 7) / 8;
}

bool getDsc(const lv_font_t* font, lv_font_glyph_dsc_t* out, uint32_t letter, uint32_t) {
    const Font& f = *static_cast<const Font*>(font->dsc);
    const bool tab = letter == '\t';
    if (tab)
        letter = ' ';
    const Glyph* end = f.glyphs() + f.head().count;
    const Glyph* g = std::lower_bound(f.glyphs(), end, letter, [](const Glyph& a, uint32_t c) { return a.code < c; });
    if (g == end || g->code != letter)
        return false; // LVGL піде у fallback
    out->adv_w = uint16_t((g->advance * (tab ? 2 : 1) + 8) >> 4);
    out->box_w = g->w;
    out->box_h = g->h;
    out->ofs_x = g->left;
    out->ofs_y = g->bottom;
    out->stride = 0;
    out->format = LV_FONT_GLYPH_FORMAT_A8;
    out->is_placeholder = false;
    out->gid.index = uint32_t(g - f.glyphs()) + 1;
    return true;
}

const void* getBitmap(lv_font_glyph_dsc_t* d, lv_draw_buf_t* buf) {
    const Font& f = *static_cast<const Font*>(d->resolved_font->dsc);
    if (!d->gid.index || !buf)
        return nullptr;
    const Glyph& g = f.glyphs()[d->gid.index - 1];
    if (!g.w || !g.h)
        return nullptr;
    const uint32_t stride = lv_draw_buf_width_to_stride(g.w, LV_COLOR_FORMAT_A8);
    const int bpp = f.head().bpp;
    const size_t row = rowBytes(g, bpp);
    const uint8_t* in = f.bitmaps() + g.offset;
    for (int y = 0; y < g.h; y++, in += row) {
        uint8_t* out = buf->data + size_t(y) * stride;
        if (bpp == 1)
            for (int x = 0; x < g.w; x++)
                out[x] = in[x >> 3] & (0x80 >> (x & 7)) ? 255 : 0;
        else
            for (int x = 0; x < g.w; x++)
                out[x] = uint8_t(((x & 1) ? in[x >> 1] & 15 : in[x >> 1] >> 4) * 17);
    }
    lv_draw_buf_flush_cache(buf, nullptr);
    return buf;
}

bool valid(const uint8_t* d, size_t size) {
    if (size < sizeof(Header))
        return false;
    const Header& h = *reinterpret_cast<const Header*>(d);
    if (memcmp(h.magic, "NFNT", 4) != 0 || h.version != 1 || (h.bpp != 1 && h.bpp != 4) || h.ascent < 0 || h.ascent > 100 ||
        h.descent < 0 || h.descent > 100 || size < sizeof(Header) + h.count * sizeof(Glyph))
        return false;
    const size_t room = size - sizeof(Header) - h.count * sizeof(Glyph);
    const Glyph* g = reinterpret_cast<const Glyph*>(d + sizeof(Header));
    for (int i = 0; i < h.count; i++) {
        if (i && g[i].code <= g[i - 1].code)
            return false;
        const size_t need = rowBytes(g[i], h.bpp) * g[i].h;
        if (g[i].offset > room || need > room - g[i].offset)
            return false;
    }
    return true;
}

} // namespace

const lv_font_t* loadFont(const std::string& path, const lv_font_t* fallback) {
    static std::vector<Font*> loaded;
    fs::Entry e;
    if (!fs::stat(path, e) || e.dir || e.size < sizeof(Header) || e.size > MAX_FILE)
        return nullptr;
    auto* data = static_cast<uint8_t*>(nilka::os::reallocLarge(nullptr, size_t(e.size)));
    FILE* file = data ? fs::open(path, "rb") : nullptr;
    const bool ok = file && fread(data, 1, size_t(e.size), file) == e.size;
    if (file)
        fs::close(file);
    if (!ok || !valid(data, size_t(e.size))) {
        free(data);
        nilka::os::log("[theme] bad font %s\n", path.c_str());
        return nullptr;
    }
    for (const Font* f : loaded)
        if (f->path == path && f->size == e.size && f->lv.fallback == fallback && memcmp(f->data, data, f->size) == 0) {
            free(data);
            return &f->lv;
        }
    auto* f = new Font;
    f->path = path;
    f->data = data;
    f->size = size_t(e.size);
    f->lv.get_glyph_dsc = getDsc;
    f->lv.get_glyph_bitmap = getBitmap;
    f->lv.base_line = std::max<int32_t>(f->head().descent, fallback->base_line);
    f->lv.line_height = f->lv.base_line + std::max<int32_t>(f->head().ascent, fallback->line_height - fallback->base_line);
    f->lv.underline_position = fallback->underline_position;
    f->lv.underline_thickness = fallback->underline_thickness;
    f->lv.fallback = fallback;
    f->lv.dsc = f;
    loaded.push_back(f);
    return &f->lv;
}

} // namespace theme
} // namespace ui
