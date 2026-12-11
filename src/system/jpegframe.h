#pragma once
// Швидке декодування кадру JPEG у RGB565 (порядок байт панелі, LV_COLOR_FORMAT_RGB565_SWAPPED) — для відео (MJPEG).
// ESP: esp_new_jpeg (SIMD ESP32-S3, у складі Arduino-ядра); sim: ui::image::decode (TJpgDec).
// Кадр вписується в out по центру (найближчий сусід), поля — чорні. Розмір екрана = розмір кадру — без копій.
#include <cstddef>
#include <cstdint>

namespace ui {

class JpegFrameDecoder {
public:
    ~JpegFrameDecoder();
    // out — outW x outH, вирівняний на 16 байт (os::allocFrame). false — не JPEG / помилка
    bool decode(const uint8_t* data, size_t n, uint16_t* out, int outW, int outH);
    int srcW = 0, srcH = 0; // розмір останнього кадру

private:
    uint16_t* tmp = nullptr; // кадр у рідному розмірі (якщо не збігається з екраном)
    size_t tmpSize = 0;
    int lastW = 0, lastH = 0; // поля вже очищені для цього розміру
    void fit(const uint16_t* src, uint16_t* out, int outW, int outH);
};

} // namespace ui
