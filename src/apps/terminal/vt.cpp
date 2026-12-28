#include "vt.h"

#include <stdio.h>

#include <algorithm>

namespace {

constexpr size_t HISTORY = NILKA_LITE ? 150 : 300; // рядків, ~50 Б кожен
constexpr int TAB = 8;

constexpr uint16_t rgb(int r, int g, int b) {
    return uint16_t((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}

constexpr uint16_t PALETTE[16] = {
    rgb(0, 0, 0),      rgb(205, 60, 60),   rgb(60, 190, 80),  rgb(205, 180, 50),  rgb(70, 120, 230), rgb(190, 80, 200),
    rgb(50, 180, 200), rgb(215, 215, 215), rgb(120, 120, 120), rgb(255, 100, 100), rgb(100, 240, 120), rgb(255, 235, 100),
    rgb(110, 165, 255), rgb(240, 130, 250), rgb(110, 235, 250), rgb(255, 255, 255),
};

uint16_t color256(int i) {
    if (i < 16)
        return PALETTE[std::max(i, 0)];
    if (i >= 232) {
        const int v = 8 + 10 * (std::min(i, 255) - 232);
        return rgb(v, v, v);
    }
    i -= 16;
    auto level = [](int c) { return c ? 55 + 40 * c : 0; };
    return rgb(level(i / 36), level(i / 6 % 6), level(i % 6));
}

} // namespace

uint16_t ansiColor(int i) {
    return PALETTE[i & 15];
}

Vt::Vt(int cols, int rows) : w(std::max(cols, 2)), h(std::max(rows, 2)) {
    main.assign(size_t(h), Row(size_t(w), blank()));
    bottom = h - 1;
    dirty.assign(size_t(h), true);
}

Vt::Cell Vt::blank() const {
    return {' ', fg, bg, 0};
}

void Vt::resize(int cols, int rows) {
    cols = std::max(cols, 2);
    rows = std::max(rows, 2);
    if (cols == w && rows == h)
        return;
    const Cell empty{' ', FG, BG, 0};
    for (std::vector<Row>* scr : {&main, &other}) {
        const bool active = scr == &main;
        if (scr->empty()) // другого екрана ще немає
            continue;
        // Менше рядків: прибираємо зверху (в історію), щоб рядок з курсором лишився видимим
        while (int(scr->size()) > rows) {
            if (active && cy < rows) {
                scr->pop_back();
                continue;
            }
            if (active) {
                cy--;
                if (!altOn)
                    remember(scr->front());
            }
            scr->erase(scr->begin());
        }
        for (Row& r : *scr)
            r.resize(size_t(cols), empty);
        while (int(scr->size()) < rows)
            scr->push_back(Row(size_t(cols), empty));
    }
    w = cols;
    h = rows;
    top = 0;
    bottom = h - 1;
    view = 0;
    wrapNext = false;
    moveTo(cx, cy);
    dirty.assign(size_t(h), true);
}

void Vt::touch(int y) {
    if (y + view < h)
        dirty[size_t(y + view)] = true;
}

void Vt::touchAll() {
    std::fill(dirty.begin(), dirty.end(), true);
}

const Vt::Row& Vt::row(int y) const {
    const int i = y - view;
    if (i >= 0)
        return main[size_t(i)];
    unpack(history[history.size() + size_t(i)], past);
    return past;
}

Vt::Line Vt::pack(const Row& r) {
    size_t n = r.size();
    while (n && r[n - 1].ch == ' ' && r[n - 1].bg == BG && !(r[n - 1].attr & (Underline | Reverse)))
        n--;
    std::string s;
    for (size_t i = 0; i < n;) {
        const Cell& c = r[i];
        size_t e = i + 1;
        while (e < n && e - i < 255 && r[e].fg == c.fg && r[e].bg == c.bg && r[e].attr == c.attr)
            e++;
        for (const int v : {c.fg & 255, c.fg >> 8, c.bg & 255, c.bg >> 8, int(c.attr), int(e - i)})
            s += char(v);
        for (; i < e; i++) {
            const uint16_t u = r[i].ch;
            if (u < 0x80) {
                s += char(u);
            } else if (u < 0x800) {
                s += char(0xC0 | u >> 6);
                s += char(0x80 | (u & 63));
            } else {
                s += char(0xE0 | u >> 12);
                s += char(0x80 | (u >> 6 & 63));
                s += char(0x80 | (u & 63));
            }
        }
    }
    return Line(s.begin(), s.end());
}

void Vt::unpack(const Line& l, Row& r) const {
    r.assign(size_t(w), Cell{' ', FG, BG, 0});
    auto b = [&](size_t i) { return uint16_t(uint8_t(l[i])); };
    size_t x = 0;
    for (size_t i = 0; i + 6 <= l.size();) {
        Cell c{' ', uint16_t(b(i) | b(i + 1) << 8), uint16_t(b(i + 2) | b(i + 3) << 8), uint8_t(l[i + 4])};
        int n = b(i + 5);
        for (i += 6; n > 0; n--) {
            const uint16_t u = b(i);
            if (u < 0x80) {
                c.ch = u;
                i += 1;
            } else if (u < 0xE0) {
                c.ch = uint16_t((u & 31) << 6 | (b(i + 1) & 63));
                i += 2;
            } else {
                c.ch = uint16_t((u & 15) << 12 | (b(i + 1) & 63) << 6 | (b(i + 2) & 63));
                i += 3;
            }
            if (x < r.size())
                r[x++] = c;
        }
    }
}

// Рядок пішов угору за екран
void Vt::remember(const Row& r) {
    history.push_back(pack(r));
    if (history.size() > HISTORY)
        history.pop_front();
    else if (view) // дивляться історію — хай рядки стоять на місці
        view++;
}

void Vt::scrollBy(int lines) {
    const int v = std::clamp(view + lines, 0, altOn ? 0 : int(history.size()));
    if (v == view)
        return;
    view = v;
    touchAll();
}

void Vt::scrollEnd() {
    scrollBy(-view);
}

bool Vt::cursorAt(int& x, int& y) const {
    x = cx;
    y = cy + view;
    return cursorOn && y < h;
}

void Vt::moveTo(int x, int y) {
    touch(cy);
    cx = std::clamp(x, 0, w - 1);
    cy = std::clamp(y, 0, h - 1);
    wrapNext = false;
    touch(cy);
}

void Vt::clear(int y, int x0, int x1) {
    Row& r = main[size_t(y)];
    std::fill(r.begin() + std::clamp(x0, 0, w), r.begin() + std::clamp(x1, 0, w), blank());
    touch(y);
}

void Vt::scrollUp(int t, int b, int n) {
    for (n = std::min(n, b - t + 1); n > 0; n--) {
        Row r = std::move(main[size_t(t)]);
        main.erase(main.begin() + t);
        if (t == 0 && !altOn)
            remember(r);
        r.assign(size_t(w), blank());
        main.insert(main.begin() + b, std::move(r));
    }
    touchAll();
}

void Vt::scrollDown(int t, int b, int n) {
    for (n = std::min(n, b - t + 1); n > 0; n--) {
        main.erase(main.begin() + b);
        main.insert(main.begin() + t, Row(size_t(w), blank()));
    }
    touchAll();
}

void Vt::lineFeed() {
    if (cy == bottom) {
        scrollUp(top, bottom, 1);
        wrapNext = false;
    } else {
        moveTo(cx, cy + 1);
    }
}

void Vt::reverseFeed() {
    if (cy == top)
        scrollDown(top, bottom, 1);
    else
        moveTo(cx, cy - 1);
}

void Vt::put(uint32_t c) {
    if (c >= 0x300 && c < 0x370) // діакритика-додаток: клітинки для неї немає
        return;
    if (wrapNext) {
        wrapNext = false;
        cx = 0;
        lineFeed();
    }
    uint16_t f = fg;
    if ((attr & Bold) && fgIndex >= 0)
        f = PALETTE[8 + fgIndex];
    main[size_t(cy)][size_t(cx)] = {uint16_t(c > 0xFFFF ? 0xFFFD : c), f, bg, attr};
    touch(cy);
    if (cx == w - 1)
        wrapNext = true;
    else
        cx++;
}

void Vt::control(uint8_t c) {
    switch (c) {
        case '\n':
        case '\v':
        case '\f':
            cx = 0;
            lineFeed();
            break;
        case '\r':
            moveTo(0, cy);
            break;
        case '\b':
            moveTo(wrapNext ? cx : cx - 1, cy);
            break;
        case '\t':
            moveTo((cx / TAB + 1) * TAB, cy);
            break;
        default:
            break;
    }
}

void Vt::write(const char* s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        const uint8_t c = uint8_t(s[i]);
        if (c == 0x1B && st != St::Osc) {
            st = St::Esc;
            cpNeed = 0;
            continue;
        }
        switch (st) {
            case St::Text:
                if (cpNeed) {
                    if ((c & 0xC0) == 0x80) {
                        cp = cp << 6 | (c & 0x3F);
                        if (--cpNeed == 0)
                            put(cp);
                        continue;
                    }
                    cpNeed = 0; // обірваний символ
                    put(0xFFFD);
                }
                if (c < 0x20 || c == 0x7F) {
                    control(c);
                } else if (c < 0x80) {
                    put(c);
                } else if (c >= 0xC2 && c < 0xF5) {
                    cpNeed = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
                    cp = c & (0x3F >> cpNeed);
                } else {
                    put(0xFFFD);
                }
                break;
            case St::Esc:
                st = St::Text;
                switch (c) {
                    case '[':
                        st = St::Csi;
                        args.clear();
                        prefix = 0;
                        argOpen = false;
                        break;
                    case ']':
                        st = St::Osc;
                        break;
                    case '(':
                    case ')':
                        st = St::Skip;
                        break;
                    case '7':
                        saved = {cx, cy, fg, bg, attr};
                        break;
                    case '8':
                        fg = saved.fg;
                        bg = saved.bg;
                        attr = saved.attr;
                        moveTo(saved.x, saved.y);
                        break;
                    case 'D':
                        lineFeed();
                        break;
                    case 'E':
                        cx = 0;
                        lineFeed();
                        break;
                    case 'M':
                        reverseFeed();
                        break;
                    case 'c':
                        setAlt(false, false);
                        fg = FG;
                        bg = BG;
                        attr = 0;
                        fgIndex = -1;
                        cursorOn = true;
                        appCursor = false;
                        top = 0;
                        bottom = h - 1;
                        for (int y = 0; y < h; y++)
                            clear(y, 0, w);
                        moveTo(0, 0);
                        break;
                    default:
                        break;
                }
                break;
            case St::Csi:
                if (c >= '0' && c <= '9') {
                    if (!argOpen && args.size() < 16)
                        args.push_back(0);
                    argOpen = true;
                    if (!args.empty())
                        args.back() = std::min(args.back() * 10 + (c - '0'), 99999);
                } else if (c == ';' || c == ':') {
                    if (!argOpen && args.size() < 16)
                        args.push_back(0);
                    argOpen = false;
                } else if (c >= '<' && c <= '?') {
                    prefix = char(c);
                } else if (c >= 0x40 && c <= 0x7E) {
                    st = St::Text;
                    csi(char(c));
                } else if (c < 0x20) {
                    control(c);
                }
                break;
            case St::Osc: // заголовок вікна тощо: до BEL або ESC
                if (c == 7)
                    st = St::Text;
                else if (c == 0x1B)
                    st = St::OscEsc;
                break;
            case St::OscEsc:
            case St::Skip:
                st = St::Text;
                break;
        }
    }
}

int Vt::arg(size_t i, int def) const {
    return i < args.size() && args[i] ? args[i] : def;
}

void Vt::setAlt(bool on, bool saveCursor) {
    if (on == altOn)
        return;
    if (on && saveCursor)
        savedMain = {cx, cy, fg, bg, attr};
    view = 0;
    altOn = on;
    if (on)
        other.assign(size_t(h), Row(size_t(w), blank()));
    main.swap(other);
    if (!on)
        std::vector<Row>().swap(other);
    if (on)
        for (int y = 0; y < h; y++)
            clear(y, 0, w);
    else if (saveCursor) {
        fg = savedMain.fg;
        bg = savedMain.bg;
        attr = savedMain.attr;
        moveTo(savedMain.x, savedMain.y);
    }
    touchAll();
}

void Vt::csi(char f) {
    if (prefix) {
        if (prefix == '?' && (f == 'h' || f == 'l')) {
            const bool on = f == 'h';
            for (int a : args) {
                if (a == 25) {
                    cursorOn = on;
                    touch(cy);
                } else if (a == 1049 || a == 1047 || a == 47) {
                    setAlt(on, a == 1049);
                } else if (a == 1) {
                    appCursor = on;
                }
            }
        }
        return;
    }
    const int n = arg(0, 1);
    switch (f) {
        case 'A':
            moveTo(cx, std::max(cy - n, cy >= top ? top : 0));
            break;
        case 'B':
        case 'e':
            moveTo(cx, std::min(cy + n, cy <= bottom ? bottom : h - 1));
            break;
        case 'C':
        case 'a':
            moveTo(cx + n, cy);
            break;
        case 'D':
            moveTo(cx - n, cy);
            break;
        case 'E':
            moveTo(0, cy + n);
            break;
        case 'F':
            moveTo(0, cy - n);
            break;
        case 'G':
        case '`':
            moveTo(n - 1, cy);
            break;
        case 'd':
            moveTo(cx, n - 1);
            break;
        case 'H':
        case 'f':
            moveTo(arg(1, 1) - 1, n - 1);
            break;
        case 'J': {
            const int m = arg(0, 0);
            if (m == 0)
                clear(cy, cx, w);
            if (m == 1)
                clear(cy, 0, cx + 1);
            for (int y = m == 0 ? cy + 1 : 0; y < (m == 1 ? cy : h); y++)
                clear(y, 0, w);
            if (m == 3)
                history.clear(), view = 0, touchAll();
            break;
        }
        case 'K': {
            const int m = arg(0, 0);
            clear(cy, m == 0 ? cx : 0, m == 1 ? cx + 1 : w);
            break;
        }
        case 'L':
            if (cy >= top && cy <= bottom)
                scrollDown(cy, bottom, n);
            break;
        case 'M':
            if (cy >= top && cy <= bottom)
                for (int i = std::min(n, bottom - cy + 1); i > 0; i--) { // не scrollUp: в історію це не йде
                    main.erase(main.begin() + cy);
                    main.insert(main.begin() + bottom, Row(size_t(w), blank()));
                }
            touchAll();
            break;
        case '@':
        case 'P': {
            Row& r = main[size_t(cy)];
            const int k = std::min(n, w - cx);
            if (f == 'P') {
                r.erase(r.begin() + cx, r.begin() + cx + k);
                r.resize(size_t(w), blank());
            } else {
                r.insert(r.begin() + cx, size_t(k), blank());
                r.resize(size_t(w));
            }
            touch(cy);
            break;
        }
        case 'X':
            clear(cy, cx, cx + n);
            break;
        case 'S':
            scrollUp(top, bottom, n);
            break;
        case 'T':
            scrollDown(top, bottom, n);
            break;
        case 'r': {
            const int t = arg(0, 1) - 1, b = std::min(arg(1, h), h) - 1;
            if (t < b) {
                top = t;
                bottom = b;
                moveTo(0, 0);
            }
            break;
        }
        case 's':
            saved = {cx, cy, fg, bg, attr};
            break;
        case 'u':
            moveTo(saved.x, saved.y);
            break;
        case 'm':
            sgr();
            break;
        case 'n':
            if (arg(0, 0) == 6) {
                char b[24];
                snprintf(b, sizeof(b), "\x1b[%d;%dR", cy + 1, cx + 1);
                reply += b;
            } else if (arg(0, 0) == 5) {
                reply += "\x1b[0n";
            }
            break;
        case 'c':
            reply += "\x1b[?6c";
            break;
        default:
            break;
    }
}

void Vt::sgr() {
    if (args.empty())
        args.push_back(0);
    for (size_t i = 0; i < args.size(); i++) {
        const int a = args[i];
        if (a == 0) {
            fg = FG;
            bg = BG;
            fgIndex = -1;
            attr = 0;
        } else if (a == 1) {
            attr |= Bold;
        } else if (a == 2) {
            attr |= Dim;
        } else if (a == 4) {
            attr |= Underline;
        } else if (a == 7) {
            attr |= Reverse;
        } else if (a == 22) {
            attr &= uint8_t(~(Bold | Dim));
        } else if (a == 24) {
            attr &= uint8_t(~Underline);
        } else if (a == 27) {
            attr &= uint8_t(~Reverse);
        } else if (a >= 30 && a <= 37) {
            fgIndex = a - 30;
            fg = PALETTE[fgIndex];
        } else if (a >= 90 && a <= 97) {
            fgIndex = -1;
            fg = PALETTE[a - 82];
        } else if (a >= 40 && a <= 47) {
            bg = PALETTE[a - 40];
        } else if (a >= 100 && a <= 107) {
            bg = PALETTE[a - 92];
        } else if (a == 39) {
            fgIndex = -1;
            fg = FG;
        } else if (a == 49) {
            bg = BG;
        } else if ((a == 38 || a == 48) && i + 2 < args.size()) {
            uint16_t c = 0;
            if (args[i + 1] == 5) {
                c = color256(args[i + 2]);
                i += 2;
            } else if (args[i + 1] == 2 && i + 4 < args.size()) {
                c = rgb(args[i + 2] & 255, args[i + 3] & 255, args[i + 4] & 255);
                i += 4;
            } else {
                break;
            }
            if (a == 38) {
                fg = c;
                fgIndex = -1;
            } else {
                bg = c;
            }
        }
    }
}
