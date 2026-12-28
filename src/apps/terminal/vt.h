#pragma once
// Екран текстового термінала (як у xterm, але лише вживане): символи UTF-8 і послідовності ANSI -> клітинки.
// Курсор, кольори 16 / 256 / RGB, жирний, підкреслений, інверсія, область прокрутки, другий екран (?1049), історія рядків.
// Без LVGL і без синхронізації — нею опікується застосунок.
#include <stddef.h>
#include <stdint.h>

#include <deque>
#include <string>
#include <vector>

#include <config.h>
#include <os.h>

class Vt {
public:
    enum Attr : uint8_t { Bold = 1, Underline = 2, Reverse = 4, Dim = 8 };
    struct Cell {
        uint16_t ch; // BMP; поза ним — U+FFFD
        uint16_t fg, bg; // RGB565
        uint8_t attr;
    };
    using Row = std::vector<Cell, nilka::os::LargeAllocator<Cell>>; // ~400 Б на рядок

    static constexpr uint16_t FG = 0xD6BA, BG = 0x0000;

    Vt(int cols, int rows);
    void resize(int cols, int rows); // рядки не переносяться наново, зайве обрізається
    void write(const char* s, size_t n); // \n — ще й повернення на початок рядка (як ONLCR)

    int cols() const {
        return w;
    }
    int rows() const {
        return h;
    }
    // Рядок y, як його видно: scroll() рядків назад в історію
    const Row& row(int y) const; // дійсний до наступного row()
    int scroll() const {
        return view;
    }
    void scrollBy(int lines); // + — у минуле; нове введення повертає вниз (scrollEnd)
    void scrollEnd();
    bool alt() const {
        return altOn;
    }
    bool appCursor = false; // стрілки — ESC O x (режим ?1)
    bool cursorAt(int& x, int& y) const; // false — схований або за межами видимого
    std::vector<bool> dirty; // рядки, що змінились (видимі); малює застосунок
    std::string reply; // відповіді програмі (ESC[6n, ESC[c) — забирає застосунок

private:
    void put(uint32_t cp);
    void control(uint8_t c);
    void csi(char final);
    void sgr();
    void lineFeed();
    void reverseFeed();
    void scrollUp(int top, int bottom, int n); // рядки вгору, знизу порожні
    void scrollDown(int top, int bottom, int n);
    void clear(int y, int x0, int x1); // [x0, x1)
    void moveTo(int x, int y);
    void setAlt(bool on, bool saveCursor);
    void touch(int y);
    void touchAll();
    Cell blank() const;
    int arg(size_t i, int def) const; // 0 і відсутній — def

    int w, h;
    std::vector<Row> main, other; // other — екран, якого зараз не видно (порожній, поки програма не попросила другий)
    // Історія — стиснуто (клітинками було понад 100 КБ): відрізки однакового кольору [fg 2, bg 2, attr, довжина] + UTF-8,
    // порожній кінець рядка відкинуто
    using Line = std::vector<char, nilka::os::LargeAllocator<char>>;
    static Line pack(const Row& r);
    void unpack(const Line& l, Row& r) const;
    void remember(const Row& r);
    std::deque<Line> history;
    mutable Row past; // розгорнутий рядок історії для row()
    int view = 0;
    int cx = 0, cy = 0;
    bool wrapNext = false; // курсор за останнім стовпцем: наступний символ — з нового рядка
    bool cursorOn = true, altOn = false;
    int top = 0, bottom = 0; // область прокрутки, включно
    uint16_t fg = FG, bg = BG;
    int fgIndex = -1; // 0..7 — жирний робить його яскравим
    uint8_t attr = 0;
    struct Saved {
        int x = 0, y = 0;
        uint16_t fg = FG, bg = BG;
        uint8_t attr = 0;
    } saved, savedMain;
    enum class St { Text, Esc, Csi, Osc, OscEsc, Skip } st = St::Text;
    std::vector<int> args;
    char prefix = 0; // '?', '>', '='
    bool argOpen = false;
    uint32_t cp = 0;
    int cpNeed = 0;
};

uint16_t ansiColor(int i); // 16 кольорів ANSI, RGB565
