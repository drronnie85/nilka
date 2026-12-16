#include "display.h"
#include "config.h"
#include "os.h"
#include "lcd_core.h"

#if NILKA_DISPLAY_ST77916 && !defined(NILKA_SIM)
// ST77916 по QSPI (Knob)

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_lcd_panel_io.h>

namespace nilka {

namespace {

struct InitCmd {
    uint8_t cmd;
    uint8_t data[14];
    uint8_t len;
    uint16_t delayMs;
};

const InitCmd initCmds[] = {
#include "st77916_init.inc"
};

constexpr uint32_t OP_WRITE_CMD = 0x02;
constexpr uint32_t OP_WRITE_COLOR = 0x32;
constexpr spi_host_device_t LCD_HOST = SPI2_HOST;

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
    esp_lcd_panel_io_tx_param(io, (OP_WRITE_CMD << 24) | (uint32_t(cmd) << 8), data, len);
}

void Display::begin(size_t maxTransferBytes) {
    lcdcore::begin(); // ядро цього таску — ядро дисплея (тут же реєструється переривання шини)
    spi_bus_config_t bus = {};
    bus.sclk_io_num = NILKA_LCD_SCK;
    bus.data0_io_num = NILKA_LCD_D0;
    bus.data1_io_num = NILKA_LCD_D1;
    bus.data2_io_num = NILKA_LCD_D2;
    bus.data3_io_num = NILKA_LCD_D3;
    bus.data4_io_num = -1;
    bus.data5_io_num = -1;
    bus.data6_io_num = -1;
    bus.data7_io_num = -1;
    bus.max_transfer_sz = maxTransferBytes;
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t cfg = {};
    cfg.cs_gpio_num = (gpio_num_t)NILKA_LCD_CS;
    cfg.dc_gpio_num = GPIO_NUM_NC;
    cfg.spi_mode = 0;
    cfg.pclk_hz = NILKA_LCD_FREQ_HZ;
    cfg.trans_queue_depth = 10;
    cfg.on_color_trans_done = onColorTransDone;
    cfg.user_ctx = nullptr;
    cfg.lcd_cmd_bits = 32;
    cfg.lcd_param_bits = 8;
    cfg.flags.quad_mode = 1;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &cfg, &io));

    // Апаратний ресет
    pinMode(NILKA_LCD_RST, OUTPUT);
    digitalWrite(NILKA_LCD_RST, HIGH);
    delay(10);
    digitalWrite(NILKA_LCD_RST, LOW);
    delay(10);
    digitalWrite(NILKA_LCD_RST, HIGH);
    delay(120);

    const uint8_t madctl = 0x00;
    const uint8_t colmod = 0x55; // RGB565
    writeCmd(0x36, &madctl, 1);
    writeCmd(0x3A, &colmod, 1);

    for (const auto& c : initCmds) {
        writeCmd(c.cmd, c.data, c.len);
        if (c.delayMs)
            delay(c.delayMs);
    }
    begun = true;
    applyRotation();
}

void Display::setPower(bool on) {
    writeCmd(on ? 0x29 : 0x28, nullptr, 0); // DISPON / DISPOFF: пам'ять панелі лишається, вмикається одразу
}

void Display::applyRotation() {
    static const uint8_t MADCTL[4] = NILKA_LCD_MADCTL_ROT;
    writeCmd(0x36, &MADCTL[rot], 1);
}

void Display::setFlushDoneCallback(FlushDoneCb cb, void* ctx) {
    flushDoneCtx = ctx;
    flushDoneCb = cb;
}

bool Display::drawBitmapNow(int x1, int y1, int x2, int y2, const void* pixels) {
    const uint8_t caset[4] = {uint8_t(x1 >> 8), uint8_t(x1), uint8_t(x2 >> 8), uint8_t(x2)};
    const uint8_t raset[4] = {uint8_t(y1 >> 8), uint8_t(y1), uint8_t(y2 >> 8), uint8_t(y2)};
    writeCmdNow(0x2A, caset, 4);
    writeCmdNow(0x2B, raset, 4);
    const size_t bytes = size_t(x2 - x1 + 1) * size_t(y2 - y1 + 1) * 2;
    const esp_err_t err = esp_lcd_panel_io_tx_color(io, (OP_WRITE_COLOR << 24) | (0x2Cu << 8), pixels, bytes);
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

#endif // NILKA_DISPLAY_ST77916
