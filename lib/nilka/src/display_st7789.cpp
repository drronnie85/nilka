#include "display.h"
#include "config.h"
#include "os.h"
#include "lcd_core.h"

#if NILKA_DISPLAY_ST7789 && !defined(NILKA_SIM)
// ST7789 по звичайному SPI з DC-піном (Лілка v2, T-Deck). Init — стандартна послідовність з даташиту.

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_lcd_panel_io.h>

namespace nilka {

namespace {

constexpr spi_host_device_t LCD_HOST = SPI2_HOST;
const uint8_t MADCTL[4] = NILKA_LCD_MADCTL_ROT;
const int XOFF[4] = NILKA_LCD_XOFF_ROT;
const int YOFF[4] = NILKA_LCD_YOFF_ROT;

esp_lcd_panel_io_handle_t io = nullptr;
Display::FlushDoneCb flushDoneCb = nullptr;
void* flushDoneCtx = nullptr;

bool IRAM_ATTR onColorTransDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void*) {
    if (flushDoneCb)
        flushDoneCb(flushDoneCtx);
    return false;
}

} // namespace

void Display::writeCmdNow(uint8_t cmd, const uint8_t* data, size_t len) {
    esp_lcd_panel_io_tx_param(io, cmd, data, len);
}

void Display::begin(size_t maxTransferBytes) {
    lcdcore::begin(); // ядро цього таску — ядро дисплея (тут же реєструється переривання шини)
#ifdef NILKA_POWER_EN
    // Без цього панель без живлення — чорний екран
    pinMode(NILKA_POWER_EN, OUTPUT);
    digitalWrite(NILKA_POWER_EN, HIGH);
    delay(20);
#endif
#ifdef NILKA_LCD_IDLE_CS
    // Сусіди по шині (SD, LoRa): з CS у повітрі вони слухали б передачі на екран і заважали одне одному
    for (const int cs : NILKA_LCD_IDLE_CS) {
        pinMode(cs, OUTPUT);
        digitalWrite(cs, HIGH);
    }
#endif
    spi_bus_config_t bus = {};
    bus.sclk_io_num = NILKA_LCD_SCK;
    bus.mosi_io_num = NILKA_LCD_MOSI;
    bus.miso_io_num = NILKA_LCD_MISO;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = maxTransferBytes;
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));
#ifdef NILKA_LCD_IDLE_CS
    gpio_set_pull_mode(gpio_num_t(NILKA_LCD_MISO), GPIO_PULLUP_ONLY);
#endif

    esp_lcd_panel_io_spi_config_t cfg = {};
    cfg.cs_gpio_num = (gpio_num_t)NILKA_LCD_CS;
    cfg.dc_gpio_num = (gpio_num_t)NILKA_LCD_DC;
    cfg.spi_mode = NILKA_LCD_SPI_MODE;
    cfg.pclk_hz = NILKA_LCD_FREQ_HZ;
    cfg.trans_queue_depth = 10;
    cfg.on_color_trans_done = onColorTransDone;
    cfg.lcd_cmd_bits = 8;
    cfg.lcd_param_bits = 8;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &cfg, &io));

#if NILKA_LCD_RST >= 0
    pinMode(NILKA_LCD_RST, OUTPUT);
    digitalWrite(NILKA_LCD_RST, LOW);
    delay(10);
    digitalWrite(NILKA_LCD_RST, HIGH);
    delay(120);
#endif

    panelInit();
    begun = true;
}

void Display::panelInit() {
    const uint8_t colmod = 0x55; // RGB565
    const uint8_t madctl = MADCTL[rot];
    writeCmd(0x01, nullptr, 0); // SWRESET
    delay(150);
    writeCmd(0x11, nullptr, 0); // SLPOUT
    delay(120);
    writeCmd(0x3A, &colmod, 1); // COLMOD
    writeCmd(0x36, &madctl, 1); // MADCTL
    writeCmd(NILKA_LCD_INVERT ? 0x21 : 0x20, nullptr, 0); // INVON (IPS-панель) / INVOFF
    writeCmd(0x13, nullptr, 0); // NORON
    writeCmd(0x29, nullptr, 0); // DISPON
    delay(20);
}

void Display::setPower(bool on) {
#if defined(NILKA_POWER_EN) && !NILKA_POWER_SHARED
    if (on) {
        digitalWrite(NILKA_POWER_EN, HIGH);
        delay(20);
        panelInit(); // панель була без живлення — усе заново
    } else {
        writeCmd(0x28, nullptr, 0); // DISPOFF
        writeCmd(0x10, nullptr, 0); // SLPIN
        delay(5);
        digitalWrite(NILKA_POWER_EN, LOW);
    }
#else
    writeCmd(on ? 0x29 : 0x28, nullptr, 0);
#endif
}

void Display::applyRotation() {
    writeCmd(0x36, &MADCTL[rot], 1);
}

void Display::setFlushDoneCallback(FlushDoneCb cb, void* ctx) {
    flushDoneCtx = ctx;
    flushDoneCb = cb;
}

bool Display::drawBitmapNow(int x1, int y1, int x2, int y2, const void* pixels) {
    x1 += XOFF[rot];
    x2 += XOFF[rot];
    y1 += YOFF[rot];
    y2 += YOFF[rot];
    const uint8_t caset[4] = {uint8_t(x1 >> 8), uint8_t(x1), uint8_t(x2 >> 8), uint8_t(x2)};
    const uint8_t raset[4] = {uint8_t(y1 >> 8), uint8_t(y1), uint8_t(y2 >> 8), uint8_t(y2)};
    writeCmdNow(0x2A, caset, 4);
    writeCmdNow(0x2B, raset, 4);
    const size_t bytes = size_t(x2 - x1 + 1) * size_t(y2 - y1 + 1) * 2;
    const esp_err_t err = esp_lcd_panel_io_tx_color(io, 0x2C, pixels, bytes);
    if (err != ESP_OK)
        os::log("[display] drawBitmap %p %u: %s\n", pixels, unsigned(bytes), esp_err_to_name(err));
    return err == ESP_OK;
}

// З будь-якого ядра: сама передача — на ядрі дисплея (lcd_core.h)
void Display::writeCmd(uint8_t cmd, const uint8_t* data, size_t len) {
    struct A {
        Display* d;
        uint8_t cmd;
        const uint8_t* data;
        size_t len;
    } a{this, cmd, data, len};
    lcdcore::run([](void* p) {
        A* a = static_cast<A*>(p);
        a->d->writeCmdNow(a->cmd, a->data, a->len);
    }, &a);
}

bool Display::drawBitmap(int x1, int y1, int x2, int y2, const void* pixels) {
    struct A {
        Display* d;
        int x1, y1, x2, y2;
        const void* px;
        bool ok;
    } a{this, x1, y1, x2, y2, pixels, false};
    lcdcore::run([](void* p) {
        A* a = static_cast<A*>(p);
        a->ok = a->d->drawBitmapNow(a->x1, a->y1, a->x2, a->y2, a->px);
    }, &a);
    return a.ok;
}

} // namespace nilka

#endif // NILKA_DISPLAY_ST7789
