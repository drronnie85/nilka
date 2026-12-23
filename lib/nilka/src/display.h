#pragma once
#include <stdint.h>
#include <stddef.h>

namespace nilka {

// Низькорівневий драйвер дисплея плати (esp_lcd panel_io): ST77916 QSPI (Knob) або ST7789 SPI (Лілка, T-Deck).
// drawBitmap() асинхронний (DMA): після завершення викликається onFlushDone.
class Display {
public:
    typedef void (*FlushDoneCb)(void* ctx);

    void begin(size_t maxTransferBytes);
    void setFlushDoneCallback(FlushDoneCb cb, void* ctx);
    // x2/y2 включно; pixels — RGB565 у порядку байт для панелі (big-endian). Лише внутрішня DMA-пам'ять
    // (DMA прямо з PSRAM не встигає за QSPI — "DMA TX underflow")
    bool drawBitmap(int x1, int y1, int x2, int y2, const void* pixels); // false — передачу не поставлено

    // Розміри з урахуванням повороту (90/270 на прямокутному — переставлені)
    int width() const;
    int height() const;

    bool isRound() const;

    // Вимкнути панель (Лілка — разом із живленням: екран, підсвітка і підсилювач звуку; NILKA_POWER_SHARED — лише
    // зображення) / увімкнути. Після ввімкнення
    // вміст панелі невизначений — перемалювати все. Поки вимкнено, drawBitmap не кликати (ui::setScreenPower стежить)
    void setPower(bool on);

    // Поворот екрана 0..3 (x90° за годинниковою), апаратно (MADCTL панелі). До begin() або наживо — тоді
    // width/height не мають змінюватись (квадратний екран): LVGL створено з тими розмірами.
    void setRotation(uint8_t r);
    uint8_t rotation() const {
        return rot;
    }
    // Координати тачу (у системі повороту 0) -> у поточну
    void touchToLogical(int16_t& x, int16_t& y) const;

private:
    // Драйвер ESP: лише з ядра дисплея (lcdcore::run — з будь-якого таску переносить туди)
    void writeCmd(uint8_t cmd, const uint8_t* data, size_t len);
    void writeCmdNow(uint8_t cmd, const uint8_t* data, size_t len);
    bool drawBitmapNow(int x1, int y1, int x2, int y2, const void* pixels);
    void panelInit(); // ST7789: налаштувати панель після подачі живлення
    void applyRotation(); // драйвер: записати поворот у панель
    uint8_t rot = 0;
    bool begun = false;
};

// Підсвітка: ШІМ або драйвер з рівнями (NILKA_LCD_BL_STEPS); на платах без керування (NILKA_LCD_BL < 0) — заглушка.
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
