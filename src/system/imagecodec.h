#pragma once
// Декодування зображень з пам'яті: BMP (8/16/24/32 біт, bitfields), PNG (lodepng), JPEG baseline (TJpgDec) — обидва з LVGL.
// Пікселі віддаються блоками RGBA8888 у Sink: великі JPEG не займають пам'ять цілком.
#include <cstddef>
#include <cstdint>
#include <string>

namespace ui {
namespace image {

struct Sink {
    virtual ~Sink() = default;
    // Розмір відомий; false — відмовитись (напр., завеликий / нема пам'яті)
    virtual bool begin(int w, int h) = 0;
    // Прямокутник w x h з (x, y): rgba — w*h*4 байт, рядки підряд
    virtual void block(int x, int y, int w, int h, const uint8_t* rgba) = 0;
    virtual bool cancelled() { // true — уже не треба (великий JPEG декодується секунди)
        return false;
    }
};

// Формат за вмістом. Повертає "" або текст помилки.
std::string decode(const uint8_t* data, size_t n, Sink& sink);

// BMP просто з файлу, рядок за рядком (рядки — у порядку файлу, зазвичай знизу): цілком у пам'ять не читає
bool bmpSize(const std::string& path, int& w, int& h); // false — не BMP
std::string decodeBmpFile(const std::string& path, Sink& sink);

// BMP, PNG, JPEG просто з файлу: у пам'яті — лише рядок-другий (~10-20 КБ). tmp — тимчасовий файл для PNG (прибирається). Черезрядкові
// й 16-бітні PNG — ні
std::string decodeFile(const std::string& path, const std::string& tmp, Sink& sink);

// Лише розмір (без декодування); false — невідомий формат
bool size(const uint8_t* data, size_t n, int& w, int& h);

bool isImagePath(const std::string& path); // .bmp .png .jpg .jpeg
bool isGifPath(const std::string& path); // .gif — лише переглядач (lv_gif), не decode()
bool isVideoPath(const std::string& path); // .mjpeg .mjpg — apps/madplayer

// Без PSRAM: PNG з файлу -> файл сирих пікселів RAW (заголовок і рядки RGB332), з якого полотно малює будь-який шматок, нічого не
// тримаючи в пам'яті (display.image_file). Пам'ять — ~10 КБ: давніше за сторінки вікна inflate бере з тимчасового файлу dst.tmp.
// Черезрядкові й 16-бітні PNG — ні. "" або текст помилки (dst тоді немає)
struct RawHead {
    char magic[4];
    uint16_t w, h;
};
constexpr char RAW_MAGIC[4] = {'N', 'R', 'A', 'W'};
std::string unpackPng(const std::string& src, const std::string& dst);

// Прочитати файл цілком у PSRAM (звільняти nilka::os::reallocLarge(p, 0)); nullptr — не вдалося
uint8_t* readFile(const std::string& path, size_t& n);

} // namespace image
} // namespace ui
