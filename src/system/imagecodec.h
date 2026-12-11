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
};

// Формат за вмістом. Повертає "" або текст помилки.
std::string decode(const uint8_t* data, size_t n, Sink& sink);

// Лише розмір (без декодування); false — невідомий формат
bool size(const uint8_t* data, size_t n, int& w, int& h);

bool isImagePath(const std::string& path); // .bmp .png .jpg .jpeg
bool isGifPath(const std::string& path); // .gif — лише переглядач (lv_gif), не decode()
bool isVideoPath(const std::string& path); // .mjpeg .mjpg — apps/videoplayer

// Прочитати файл цілком у PSRAM (звільняти nilka::os::reallocLarge(p, 0)); nullptr — не вдалося
uint8_t* readFile(const std::string& path, size_t& n);

} // namespace image
} // namespace ui
