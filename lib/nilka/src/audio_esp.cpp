// Звук на ESP32-S3: I2S (стандартний Philips, стерео 16 біт) -> ЦАП/підсилювач плати.
#include "audio.h"
#include "audio_backend.h"
#include "config.h"

#if !defined(NILKA_SIM) && NILKA_HAS_AUDIO

#include <atomic>

#include <driver/gpio.h>
#include <driver/i2s_std.h>

#include "os.h"

#ifdef NILKA_ES8311_ADDR
#include <Wire.h>
#endif

namespace nilka {
namespace audio {
namespace backend {

namespace {
i2s_chan_handle_t tx = nullptr;
bool enabled = false;
std::atomic<int> owner{0}; // кодек: 0 — вільний, 1 — динамік, 2 — мікрофон
bool claim(int who) {
    int free = 0;
    return owner.compare_exchange_strong(free, who) || free == who;
}

#ifdef NILKA_ES8311_ADDR
// Кодек ES8311 на спільній I2C (Wire уже запустила клавіатура). MCLK немає — кодек бере його з BCLK (32 fs x 8 = 256 fs)
bool codec(uint8_t reg, uint8_t v) {
    Wire.beginTransmission(uint8_t(NILKA_ES8311_ADDR));
    Wire.write(reg);
    Wire.write(v);
    return Wire.endTransmission() == 0;
}
bool codecOn(bool mic) {
    static const uint8_t SPEAKER[][2] = {
        {0x00, 0x80}, // робота, веденим
        {0x01, 0xB5}, // такт — з BCLK; тракт АЦП вимкнено
        {0x02, 0x18}, {0x03, 0x10}, {0x04, 0x10}, {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF}, // дільники: x8, 256 fs
        {0x09, 0x0C}, // I2S, 16 біт
        {0x0D, 0x01}, {0x0E, 0x02}, // живлення аналогової частини
        {0x12, 0x00}, {0x13, 0x10}, // ЦАП і вихід на підсилювач
        {0x31, 0x00}, {0x32, 0xBF}, // 0 дБ, без приглушення
        {0x37, 0x08}, // без еквалайзера
        {0, 0},
    };
    static const uint8_t MIC[][2] = {
        {0x00, 0x80},
        {0x01, 0xBA}, // такт — з BCLK; тракт ЦАП вимкнено
        {0x02, 0x18}, {0x03, 0x10}, {0x04, 0x10}, {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF},
        {0x0A, 0x0C}, // I2S, 16 біт
        {0x0D, 0x01}, {0x0E, 0x02},
        {0x14, 0x18}, // вхід MIC1, підсилення 24 дБ
        {0x17, 0xBF}, // 0 дБ
        {0x1C, 0x6A}, // без еквалайзера, постійну складову зрізає сам
        {0, 0},
    };
    for (const auto* r = mic ? MIC : SPEAKER; (*r)[0] || (*r)[1]; r++)
        if (!codec((*r)[0], (*r)[1]))
            return false;
    return true;
}
void codecOff() {
    static const uint8_t SEQ[][2] = {{0x32, 0x00}, {0x0E, 0xFF}, {0x12, 0x02}, {0x0D, 0xFA}, {0x01, 0x00}};
    for (const auto& r : SEQ)
        codec(r[0], r[1]);
}
#endif
} // namespace

bool present() {
#ifdef NILKA_ES8311_ADDR
    Wire.beginTransmission(uint8_t(NILKA_ES8311_ADDR));
    const bool ok = Wire.endTransmission() == 0;
    if (!ok)
        os::log("[audio] no ES8311 at 0x%02x\n", NILKA_ES8311_ADDR);
    return ok;
#else
    return true;
#endif
}

void end() {
#ifdef NILKA_ES8311_ADDR
    codecOff();
#endif
    if (tx) {
        pause(true);
        i2s_del_channel(tx);
        tx = nullptr;
    }
    owner = 0;
}

void route(bool level) {
#if defined(NILKA_AUDIO_SEL_PIN) && NILKA_AUDIO_SEL_PIN >= 0
    gpio_set_level(gpio_num_t(NILKA_AUDIO_SEL_PIN), level ? 1 : 0);
    os::log("[audio] route pin %d = %d\n", NILKA_AUDIO_SEL_PIN, level ? 1 : 0);
#else
    (void)level;
#endif
}

bool micBegin() {
#ifdef NILKA_ES8311_ADDR
    for (int i = 0; i < 300 && !claim(2); i++) // динамік відпускає кодек за секунду тиші
        os::sleepMs(10);
    return owner == 2 && codecOn(true);
#else
    return true;
#endif
}

void micEnd() {
#ifdef NILKA_ES8311_ADDR
    if (owner == 2) {
        codecOff();
        owner = 0;
    }
#endif
}

bool begin() {
#ifdef NILKA_ES8311_ADDR
    if (!claim(1))
        return false;
#endif
#if defined(NILKA_AUDIO_SEL_PIN) && NILKA_AUDIO_SEL_PIN >= 0
    // Перемикач джерела ЦАП: ESP32-S3 чи співпроцесор
    gpio_reset_pin(gpio_num_t(NILKA_AUDIO_SEL_PIN));
    gpio_set_direction(gpio_num_t(NILKA_AUDIO_SEL_PIN), GPIO_MODE_OUTPUT);
    route(NILKA_AUDIO_SEL_LEVEL);
#endif
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(NILKA_HAS_MIC ? I2S_NUM_1 : I2S_NUM_AUTO, I2S_ROLE_MASTER);
    // I2S0 — мікрофону: PDM на прийом уміє лише він
    cc.dma_desc_num = 4;
    cc.dma_frame_num = 256; // ~23 мс у DMA
    cc.auto_clear_after_cb = true; // недогодували — тиша, а не повтор старого буфера
    if (i2s_new_channel(&cc, &tx, nullptr) != ESP_OK) {
        tx = nullptr;
        owner = 0;
        return false;
    }
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg =
            {
                .mclk = I2S_GPIO_UNUSED,
                .bclk = gpio_num_t(NILKA_I2S_BCLK),
                .ws = gpio_num_t(NILKA_I2S_LRCK),
                .dout = gpio_num_t(NILKA_I2S_DOUT),
                .din = I2S_GPIO_UNUSED,
                .invert_flags = {},
            },
    };
    if (i2s_channel_init_std_mode(tx, &sc) != ESP_OK) {
        i2s_del_channel(tx);
        tx = nullptr;
        owner = 0;
        return false;
    }
    pause(false); // такт — раніше за кодек
#ifdef NILKA_ES8311_ADDR
    if (!codecOn(false)) {
        end();
        return false;
    }
#endif
    return true;
}

void write(const int16_t* lr, size_t frames) {
    if (!enabled)
        return;
    size_t done = 0;
    i2s_channel_write(tx, lr, frames * 4, &done, 200);
}

void pause(bool on) {
    if (!tx || enabled == !on)
        return;
    if (on)
        i2s_channel_disable(tx);
    else
        i2s_channel_enable(tx);
    enabled = !on;
}

} // namespace backend
} // namespace audio
} // namespace nilka

#endif
