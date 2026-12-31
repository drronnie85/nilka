#include "terminalapp.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <mutex>

#include "system/appmanager.h"
#include "system/dialogs/textinput.h"
#include "system/i18n.h"
#include "system/keyboard.h"
#include "system/menuapp.h"
#include "system/notify.h"
#include "system/shell/terminal.h"
#include "system/ui.h"
#include "system/users.h"
#include "vt.h"

namespace os = nilka::os;
namespace kbd = nilka::kbd;

namespace {

struct TermFont {
    const char* name;
    int w, h, ascent, count;
    const uint16_t* codes; // за зростанням
    const uint16_t* bits; // h рядків на символ, старший біт — лівий
};
#include "termfonts.inc"
constexpr int FONT_COUNT = int(sizeof(FONTS) / sizeof(FONTS[0]));
constexpr int FONT_DEFAULT = 1;

constexpr uint32_t PAINT_MS = 30, BLINK_MS = 500;
constexpr size_t PALETTE_BYTES = 16 * sizeof(lv_color32_t); // на початку буфера I4

// Символи, яких у шрифті немає, — схожим
uint16_t similar(uint16_t c) {
    switch (c) {
        case 0x2010: case 0x2011: case 0x2012: case 0x2013: return '-';
        case 0x2014: case 0x2015: return 0x2500;
        case 0x2018: case 0x2019: case 0x201B: case 0x02BC: return '\'';
        case 0x201A: return ',';
        case 0x201C: case 0x201D: case 0x201E: return '"';
        case 0x2022: case 0x2219: return 0xB7;
        case 0xA0: case 0x202F: return ' ';
        default: return c;
    }
}

// Рамки U+2500..U+256C: біти 1 ліворуч, 2 праворуч, 4 угору, 8 униз; 16 — подвійна. 0 — не знаємо
uint8_t boxLines(uint16_t c) {
    switch (c) {
        case 0x2500: case 0x2501: case 0x2504: case 0x2508: return 3;
        case 0x2502: case 0x2503: case 0x2506: case 0x250A: return 12;
        case 0x250C: case 0x250F: case 0x256D: return 10;
        case 0x2510: case 0x2513: case 0x256E: return 9;
        case 0x2514: case 0x2517: case 0x2570: return 6;
        case 0x2518: case 0x251B: case 0x256F: return 5;
        case 0x251C: case 0x2523: return 14;
        case 0x2524: case 0x252B: return 13;
        case 0x252C: case 0x2533: return 11;
        case 0x2534: case 0x253B: return 7;
        case 0x253C: case 0x254B: return 15;
        case 0x2550: return 16 | 3;
        case 0x2551: return 16 | 12;
        case 0x2554: return 16 | 10;
        case 0x2557: return 16 | 9;
        case 0x255A: return 16 | 6;
        case 0x255D: return 16 | 5;
        case 0x2560: return 16 | 14;
        case 0x2563: return 16 | 13;
        case 0x2566: return 16 | 11;
        case 0x2569: return 16 | 7;
        case 0x256C: return 16 | 15;
        default: return 0;
    }
}

// Рядки символу (старший біт — лівий) у out
void glyph(const TermFont& f, uint16_t c, uint16_t* out) {
    memset(out, 0, size_t(f.h) * 2);
    c = similar(c);
    if (c == ' ')
        return;
    const uint16_t* end = f.codes + f.count;
    const uint16_t* p = std::lower_bound(f.codes, end, c);
    if (p != end && *p == c) {
        memcpy(out, f.bits + size_t(p - f.codes) * f.h, size_t(f.h) * 2);
        return;
    }
    const uint16_t full = uint16_t(0xFFFF << (16 - f.w));
    const int mx = f.w / 2, my = f.h / 2;
    if (const uint8_t b = boxLines(c)) {
        auto lines = [&](int dx, int dy) {
            for (int y = 0; y < f.h; y++)
                for (int x = 0; x < f.w; x++)
                    if ((y == my + dy && (((b & 1) && x <= mx + 1) || ((b & 2) && x >= mx - 1))) ||
                        (x == mx + dx && (((b & 4) && y <= my + 1) || ((b & 8) && y >= my - 1))))
                        out[y] |= uint16_t(0x8000 >> x);
        };
        if (b & 16) {
            lines(-1, -1);
            lines(1, 1);
        } else {
            lines(0, 0);
        }
    } else if (c >= 0x2581 && c <= 0x2588) { // стовпчики знизу
        for (int y = f.h - f.h * (c - 0x2580) / 8; y < f.h; y++)
            out[y] = full;
    } else if (c >= 0x2589 && c <= 0x258F) { // смужки зліва
        for (int y = 0; y < f.h; y++)
            out[y] = uint16_t(0xFFFF << (16 - std::max(1, f.w * (0x2590 - c) / 8)));
    } else if (c == 0x2580) {
        for (int y = 0; y < my; y++)
            out[y] = full;
    } else if (c == 0x2590) {
        for (int y = 0; y < f.h; y++)
            out[y] = uint16_t(full & (0xFFFF >> mx));
    } else if (c >= 0x2591 && c <= 0x2593) {
        for (int y = 0; y < f.h; y++)
            for (int x = 0; x < f.w; x++)
                if (c == 0x2591 ? (x + y * 2) % 4 == 0 : c == 0x2592 ? (x + y) % 2 == 0 : (x + y * 2) % 4 != 0)
                    out[y] |= uint16_t(0x8000 >> x);
    } else if (c == 0x2026) { // …
        for (int x = 0; x < f.w; x += 2)
            out[f.ascent - 1] |= uint16_t(0x8000 >> x);
    } else { // невідомий — рамка
        for (int y = 2; y < f.ascent; y++)
            for (int x = 1; x < f.w - 1; x++)
                if (y == 2 || y == f.ascent - 1 || x == 1 || x == f.w - 2)
                    out[y] |= uint16_t(0x8000 >> x);
    }
}

} // namespace

// Спільне для застосунку й таску; живе, поки тримає хоч один
struct TerminalApp::Session {
    std::mutex m;
    Vt vt; // під m
    std::string input; // під m
    int cols, rows; // під m: бажаний розмір
    os::Signal wake;
    std::atomic<bool> quit{false}, done{false}, busy{false};
    std::string user;
    std::string command; // виконати одразу після запрошення й скінчити
    Session(int c, int r, std::string user) : vt(c, r), cols(c), rows(r), user(std::move(user)) {
    }
    void send(const std::string& bytes) {
        {
            std::lock_guard<std::mutex> l(m);
            vt.scrollEnd();
            input += bytes;
        }
        wake.give();
    }
};

namespace {

using SessionPtr = std::shared_ptr<TerminalApp::Session>;

class VtOutput : public shell::Output {
public:
    explicit VtOutput(TerminalApp::Session& s) : s(s) {
    }
    void write(const char* d, size_t n) override {
        std::lock_guard<std::mutex> l(s.m);
        s.vt.write(d, n);
        s.input += s.vt.reply; // відповідь на ESC[6n — як від справжнього термінала, вводом
        s.vt.reply.clear();
    }

private:
    TerminalApp::Session& s;
};

void sessionTask(void* p) {
    SessionPtr s = std::move(*static_cast<SessionPtr*>(p));
    delete static_cast<SessionPtr*>(p);
    nilka::os::survive("terminal", [&] {
        VtOutput out(*s);
        shell::Terminal term(out, s->user, "screen");
        int cols, rows;
        {
            std::lock_guard<std::mutex> l(s->m);
            cols = s->cols;
            rows = s->rows;
        }
        term.resize(cols, rows);
        term.start();
        for (char c : s->command.empty() ? std::string() : s->command + "\n")
            term.key(uint8_t(c));
        while (term.alive() && !s->quit) {
            term.poll();
            s->busy = term.busy();
            if (!s->command.empty() && !s->busy)
                break; // лише ця команда: після модальної root-оболонки не лишаємо
            std::string in;
            {
                std::lock_guard<std::mutex> l(s->m);
                in.swap(s->input);
                cols = s->cols;
                rows = s->rows;
            }
            term.resize(cols, rows); // той самий — нічого не робить
            for (char c : in)
                if (term.alive())
                    term.key(uint8_t(c));
            if (in.empty())
                s->wake.wait(20);
        }
    });
    if (!s->command.empty()) {
        const std::string text = std::string("\r\x1b[K\r\n") + ui::tr(NILKA_HAS_TOUCH ? "Tap to close" : "Press any key to close");
        std::lock_guard<std::mutex> l(s->m);
        s->vt.write(text.data(), text.size());
    }
    s->done = true;
}

} // namespace

TerminalApp::TerminalApp(std::string command) : App("terminal"), command(std::move(command)) {
    setWallpaper(false);
}

TerminalApp::TerminalApp(std::string command, std::string user)
    : App("terminal"), command(std::move(command)), user(std::move(user)), modal(true) {
    setWallpaper(false);
}

TerminalApp::~TerminalApp() {
    os::freeFrame(px);
}

void TerminalApp::onCreate() {
    lv_obj_t* scr = screen();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    font = LV_CLAMP(0, int(users::prefInt("terminal", "font", FONT_DEFAULT)), FONT_COUNT - 1);
    layout();
    const std::string who = modal ? user : users::session();
    s = std::make_shared<Session>(cols, rows, who.empty() ? "nilka" : who);
    s->command = command;
    s->busy = !command.empty(); // поки таск не почав команду, вона не скінчена
    os::startTask("terminal", sessionTask, new SessionPtr(s), NILKA_STACK(24 * 1024, 10 * 1024), 1, -1, true);
    timer = lv_timer_create(
        [](lv_timer_t* t) {
            static_cast<TerminalApp*>(lv_timer_get_user_data(t))->paint();
        },
        PAINT_MS, this
    );
    if (!kbd::connected() && !modal)
        ui::notify(ui::tr("Tap to type, hold for keys"), 2500, ui::NotifyKind::Silent);
}

void TerminalApp::onDestroy() {
    lv_timer_delete(timer);
    s->quit = true;
    s->wake.give();
}

// Сітка: на круглому — прямокутник, вписаний у коло (статусбар лишається над ним), на прямокутному — від верху
void TerminalApp::layout() {
    const TermFont& f = FONTS[font];
    const ui::Screen& d = display();
    if (d.round) {
        const float r2 = float(d.w) * float(d.w) * 0.97f;
        cols = int(float(d.w) * 0.84f) / f.w;
        rows = int(sqrtf(r2 - float(cols * f.w) * float(cols * f.w))) / f.h;
    } else {
#ifdef NILKA_DISPLAY_CORNER
        constexpr int SIDE = NILKA_DISPLAY_CORNER / 7, BOTTOM = NILKA_DISPLAY_CORNER / 4; // скруглені кути панелі
#else
        constexpr int SIDE = 2, BOTTOM = 2;
#endif
        lv_obj_update_layout(screen());
        cols = (d.w - 2 * SIDE) / f.w;
        rows = (lv_obj_get_content_height(screen()) - BOTTOM) / f.h;
    }
    const int32_t w = cols * f.w, h = rows * f.h;
#if NILKA_LITE // RGB565 просив би 55 КБ одним блоком — стільки цілих немає
    constexpr lv_color_format_t FORMAT = LV_COLOR_FORMAT_I4;
    const size_t stride = size_t(w + 1) / 2, bytes = PALETTE_BYTES + stride * size_t(h);
#else
    constexpr lv_color_format_t FORMAT = LV_COLOR_FORMAT_RGB565;
    const size_t stride = size_t(w) * 2, bytes = stride * size_t(h);
#endif
    uint16_t* mem = static_cast<uint16_t*>(os::allocFrame(bytes));
    if (!mem) {
        ui::notify(ui::tr("Not enough memory"), 4000, ui::NotifyKind::Error);
        return;
    }
    memset(mem, 0, bytes);
    lv_draw_buf_init(&buf, uint32_t(w), uint32_t(h), FORMAT, uint32_t(stride), mem, uint32_t(bytes));
#if NILKA_LITE
    for (int i = 0; i < 16; i++) {
        const uint16_t c = ansiColor(i);
        lv_draw_buf_set_palette(&buf, uint8_t(i), lv_color32_make(uint8_t((c >> 11) * 255 / 31), uint8_t(((c >> 5) & 63) * 255 / 63), uint8_t((c & 31) * 255 / 31), 255));
    }
#endif
    if (!view)
        view = lv_canvas_create(screen());
    lv_canvas_set_draw_buf(view, &buf);
    lv_obj_align(view, d.round ? LV_ALIGN_CENTER : LV_ALIGN_TOP_MID, 0, 0);
    os::freeFrame(px);
    px = mem;
    cursorX = cursorY = -1;
    if (s) {
        std::lock_guard<std::mutex> l(s->m);
        s->cols = cols;
        s->rows = rows;
        s->vt.resize(cols, rows);
        std::fill(s->vt.dirty.begin(), s->vt.dirty.end(), true);
    }
}

void TerminalApp::setFont(int index) {
    index = LV_CLAMP(0, index, FONT_COUNT - 1);
    if (index == font)
        return;
    font = index;
    users::putPrefInt("terminal", "font", font);
    layout();
}

// Під s->m
#if NILKA_LITE
// Найближчий з 16 кольорів палітри
uint8_t nearest(uint16_t c) {
    static uint16_t last = 0;
    static uint8_t lastIndex = 0;
    if (c == last)
        return lastIndex;
    int best = 1 << 30;
    last = c;
    for (int i = 0; i < 16; i++) {
        const uint16_t p = ansiColor(i);
        const int r = (c >> 11) - (p >> 11), g = (((c >> 5) & 63) - ((p >> 5) & 63)) / 2, b = (c & 31) - (p & 31);
        const int d = r * r + g * g + b * b;
        if (d < best) {
            best = d;
            lastIndex = uint8_t(i);
        }
    }
    return lastIndex;
}
#endif

void TerminalApp::drawRow(int y) {
    const TermFont& f = FONTS[font];
    const Vt::Row& r = s->vt.row(y);
    const int stride = cols * f.w;
    uint16_t g[20];
    for (int x = 0; x < cols && x < int(r.size()); x++) {
        const Vt::Cell& c = r[size_t(x)];
        uint16_t fg = c.fg, bg = c.bg;
        if (c.attr & Vt::Dim)
            fg = uint16_t((fg >> 1) & 0x7BEF);
        if (c.attr & Vt::Reverse)
            std::swap(fg, bg);
        if (x == cursorX && y == cursorY)
            std::swap(fg, bg);
        glyph(f, c.ch, g);
        if (c.attr & Vt::Underline)
            g[std::min(f.ascent + 1, f.h - 1)] = 0xFFFF;
#if NILKA_LITE
        const uint8_t ink = nearest(fg), paper = nearest(bg);
        uint8_t* d = reinterpret_cast<uint8_t*>(px) + PALETTE_BYTES + size_t(y * f.h) * size_t((stride + 1) / 2);
        for (int gy = 0; gy < f.h; gy++, d += (stride + 1) / 2)
            for (int gx = 0; gx < f.w; gx++) {
                const int at = x * f.w + gx;
                const uint8_t v = (g[gy] & (0x8000 >> gx)) ? ink : paper;
                d[at / 2] = at & 1 ? uint8_t((d[at / 2] & 0xF0) | v) : uint8_t((d[at / 2] & 0x0F) | (v << 4));
            }
#else
        uint16_t* d = px + size_t(y * f.h) * size_t(stride) + x * f.w;
        for (int gy = 0; gy < f.h; gy++, d += stride)
            for (int gx = 0; gx < f.w; gx++)
                d[gx] = (g[gy] & (0x8000 >> gx)) ? fg : bg;
#endif
    }
}

void TerminalApp::paint() {
    if (s->done && command.empty()) {
        close();
        return;
    }
    if (!px)
        return;
    const TermFont& f = FONTS[font];
    const uint32_t now = os::millis();
    if (now - blinkAt >= BLINK_MS) {
        blinkAt = now;
        blinkOn = !blinkOn;
    }
    int first = -1, last = -1;
    {
        std::lock_guard<std::mutex> l(s->m);
        Vt& vt = s->vt;
        int x, y;
        if (!vt.cursorAt(x, y) || !blinkOn)
            x = y = -1;
        if (x != cursorX || y != cursorY) {
            if (cursorY >= 0 && cursorY < rows)
                vt.dirty[size_t(cursorY)] = true;
            if (y >= 0)
                vt.dirty[size_t(y)] = true;
            cursorX = x;
            cursorY = y;
        }
        for (int i = 0; i < rows; i++)
            if (vt.dirty[size_t(i)]) {
                vt.dirty[size_t(i)] = false;
                drawRow(i);
                if (first < 0)
                    first = i;
                last = i;
            }
    }
    if (first < 0)
        return;
    lv_area_t a;
    lv_obj_get_coords(view, &a);
    a.y2 = a.y1 + (last + 1) * f.h - 1;
    a.y1 += first * f.h;
    lv_obj_invalidate_area(view, &a);
}

void TerminalApp::send(const std::string& bytes) {
    s->send(bytes);
    blinkOn = true; // курсор видно, поки друкують
    blinkAt = os::millis();
}

void TerminalApp::arrow(char dir, int mods) {
    if (mods) {
        const int m = 1 + ((mods & kbd::Shift) ? 1 : 0) + ((mods & kbd::Alt) ? 2 : 0) + ((mods & kbd::Ctrl) ? 4 : 0);
        send("\x1b[1;" + std::to_string(m) + dir);
        return;
    }
    bool app;
    {
        std::lock_guard<std::mutex> l(s->m);
        app = s->vt.appCursor;
    }
    send(std::string(app ? "\x1bO" : "\x1b[") + dir);
}

bool TerminalApp::keyboard(const nilka::Event& e) {
    if (e.type == nilka::EventType::KbdUp)
        return true;
    const uint8_t c = e.kbd.code;
    const int m = e.kbd.mods & (kbd::Ctrl | kbd::Alt | kbd::Shift);
    const std::string alt = (m & kbd::Alt) ? "\x1b" : "";
    switch (c) {
        case kbd::Up: arrow('A', m); return true;
        case kbd::Down: arrow('B', m); return true;
        case kbd::Right: arrow('C', m); return true;
        case kbd::Left: arrow('D', m); return true;
        case kbd::Home: send("\x1b[H"); return true;
        case kbd::End: send("\x1b[F"); return true;
        case kbd::Insert: send("\x1b[2~"); return true;
        case kbd::Delete: send("\x1b[3~"); return true;
        case kbd::PageUp:
        case kbd::PageDown:
            if (m & kbd::Shift) {
                std::lock_guard<std::mutex> l(s->m);
                s->vt.scrollBy(c == kbd::PageUp ? rows - 1 : 1 - rows);
            } else {
                send(c == kbd::PageUp ? "\x1b[5~" : "\x1b[6~");
            }
            return true;
        case kbd::Enter:
        case kbd::PadEnter: send(alt + "\r"); return true;
        case kbd::Backspace: send(alt + "\x7f"); return true;
        case kbd::Esc: send("\x1b"); return true;
        case kbd::Tab: send((m & kbd::Shift) ? "\x1b[Z" : "\t"); return true;
        case kbd::Menu: keysMenu(); return true;
        default: break;
    }
    if (c >= kbd::F1 && c <= kbd::F12) {
        static const char* const F[] = {"OP", "OQ", "OR", "OS", "[15~", "[17~", "[18~", "[19~", "[20~", "[21~", "[23~", "[24~"};
        std::string k = F[c - kbd::F1];
        if (m) { // xterm: [17~ -> [17;2~, OP -> [1;2P
            const std::string mod = ";" + std::to_string(1 + ((m & kbd::Shift) ? 1 : 0) + ((m & kbd::Alt) ? 2 : 0) + ((m & kbd::Ctrl) ? 4 : 0));
            k = k[0] == 'O' ? "[1" + mod + k[1] : k.substr(0, k.size() - 1) + mod + "~";
        }
        send("\x1b" + k);
        return true;
    }
    if (m & kbd::Ctrl) { // за місцем клавіші: ^C працює і в українській розкладці
        if (c == kbd::Equal || c == kbd::PadPlus)
            setFont(font + 1);
        else if (c == kbd::Minus || c == kbd::PadMinus)
            setFont(font - 1);
        else if (c >= kbd::A && c <= kbd::Z)
            send(alt + char(c - kbd::A + 1));
        else if (c == kbd::LBracket)
            send("\x1b");
        else if (c == kbd::Backslash)
            send("\x1c");
        else if (c == kbd::RBracket)
            send("\x1d");
        return true;
    }
    const std::string t = ui::keyboard::text(e);
    if (!t.empty())
        send(alt + t);
    return true;
}

void TerminalApp::typeLine() {
    SessionPtr ss = s; // колбек — після закриття діалогу; застосунку вже може не бути
    ui::AppManager::open(new ui::TextInput(ui::tr("Command"), "", ui::TextInput::Plain, [ss](const std::string& t) {
        // програмі — лише текст (Enter є в меню клавіш); ssh з пульта — зазвичай команди: з Enter
        ss->send(ss->busy && ss->command.empty() ? t : t + "\r");
    }));
}

void TerminalApp::keysMenu() {
    auto* m = new ui::MenuApp(ui::tr("Keys"));
    auto key = [&](const char* icon, const char* name, const char* bytes) {
        m->add(icon, name, [this, m, bytes] {
            send(bytes);
            m->close();
        });
    };
    key(LV_SYMBOL_CLOSE, "Ctrl+C", "\x03");
    key(LV_SYMBOL_NEW_LINE, "Enter", "\r");
    key(LV_SYMBOL_RIGHT, "Tab", "\t");
    key(LV_SYMBOL_UP, "Up", "\x1b[A");
    key(LV_SYMBOL_DOWN, "Down", "\x1b[B");
    key(LV_SYMBOL_STOP, "Esc", "\x1b");
    key(LV_SYMBOL_EJECT, "Ctrl+D", "\x04");
    key(LV_SYMBOL_PAUSE, "Ctrl+Z", "\x1a");
    const int i = m->count();
    m->add(LV_SYMBOL_EDIT, std::string(ui::tr("Font")) + "\t" + FONTS[font].name, [this, m, i] {
        setFont((font + 1) % FONT_COUNT);
        m->setText(i, std::string(ui::tr("Font")) + "\t" + FONTS[font].name);
    });
    ui::AppManager::open(m);
}

// Модальний: ні вводу, ні виходу, лише гортати; команда скінчилась — будь-яка інша дія закриває
bool TerminalApp::modalEvent(const nilka::Event& e) {
    using nilka::EventType;
    using nilka::Key;
    int lines = 0;
    const bool key = e.type == EventType::KeyDown || e.type == EventType::KeyRepeat;
    const bool kb = e.type == EventType::KbdDown || e.type == EventType::KbdRepeat;
    if (e.type == EventType::Rotate) {
        lines = -2 * e.delta;
    } else if (e.type == EventType::TouchDown) {
        dragY = e.pt.y;
    } else if (e.type == EventType::TouchMove) {
        lines = (e.pt.y - dragY) / FONTS[font].h;
        dragY += lines * FONTS[font].h;
    } else if ((key && e.key == Key::Up) || (kb && e.kbd.code == kbd::Up)) {
        lines = 1;
    } else if ((key && e.key == Key::Down) || (kb && e.kbd.code == kbd::Down)) {
        lines = -1;
    } else if (kb && (e.kbd.code == kbd::PageUp || e.kbd.code == kbd::PageDown)) {
        lines = e.kbd.code == kbd::PageUp ? rows - 1 : 1 - rows;
    } else if (s->done) {
        if (e.type == EventType::KeyDown || e.type == EventType::KbdDown || e.action == nilka::Action::Activate) {
            close();
            return true;
        }
        return e.action != nilka::Action::Back; // Back — закриває AppManager
    }
    if (lines) {
        std::lock_guard<std::mutex> l(s->m);
        s->vt.scrollBy(lines);
    }
    return true;
}

bool TerminalApp::onEvent(const nilka::Event& e) {
    using nilka::EventType;
    using nilka::Key;
    if (modal)
        return modalEvent(e);
    if (s->done && !command.empty() && (e.type == EventType::KeyDown || e.type == EventType::KbdDown || e.action == nilka::Action::Activate)) {
        close();
        return true;
    }
    switch (e.type) {
        case EventType::KbdDown:
        case EventType::KbdUp:
        case EventType::KbdRepeat:
            return keyboard(e);
        case EventType::Rotate:
            if (s->busy) {
                for (int i = abs(e.delta); i > 0; i--)
                    arrow(e.delta > 0 ? 'B' : 'A');
            } else {
                std::lock_guard<std::mutex> l(s->m);
                s->vt.scrollBy(-2 * e.delta);
            }
            return true;
        case EventType::TouchDown:
            dragY = e.pt.y;
            return false;
        case EventType::TouchMove: {
            const int step = FONTS[font].h, n = (e.pt.y - dragY) / step;
            if (n) {
                dragY += n * step;
                std::lock_guard<std::mutex> l(s->m);
                s->vt.scrollBy(n);
            }
            return false;
        }
        case EventType::KeyDown:
        case EventType::KeyRepeat:
            switch (e.key) {
                case Key::Up: arrow('A'); return true;
                case Key::Down: arrow('B'); return true;
                case Key::Right: arrow('C'); return true;
                case Key::Left: arrow('D'); return true;
                case Key::Select:
                    if (e.type == EventType::KeyDown)
                        send("\t");
                    return true;
                default: break;
            }
            break;
        default:
            break;
    }
    if (e.action == nilka::Action::Activate) {
        typeLine();
        return true;
    }
    if (e.action == nilka::Action::Menu) {
        keysMenu();
        return true;
    }
    return false;
}
