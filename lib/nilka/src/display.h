#pragma once
#include <stdint.h>
#include <stddef.h>

namespace nilka {

// Низькорівневий драйвер дисплея плати (esp_lcd panel_io): ST77916 QSPI (Knob) або ST7789 SPI (Лілка).
// drawBitmap() асинхронний (DMA): після завершення викликається onFlushDone.
class Display {
public:
    typedef void (*FlushDoneCb)(void* ctx);

    void begin(size_t maxTransferBytes);
    void setFlushDoneCallback(FlushDoneCb cb, void* ctx);
    // x2/y2 включно; pixels — RGB565 у порядку байт для панелі (big-endian). Лише внутрішня DMA-пам'ять
    // (DMA прямо з PSRAM не встигає за QSPI — "DMA TX underflow")
    bool drawBitmap(int x1, int y1, int x2, int y2, const void* pixels); // false — передачу не поставлено

    int width() const;
    int height() const;

    bool isRound() const;

private:
    void writeCmd(uint8_t cmd, const uint8_t* data, size_t len);
};

// PWM-підсвітка; на платах без керування (NILKA_LCD_BL < 0) — заглушка.
class Backlight {
public:
    void begin();
    void set(uint8_t percent); // 0..100
    uint8_t get() const {
        return level;
    }

private:
    uint8_t level = 0;
};

} // namespace nilka
