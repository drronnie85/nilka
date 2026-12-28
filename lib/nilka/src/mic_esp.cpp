// Цифровий мікрофон PDM на ESP32-S3: I2S0 (лише він уміє PDM на прийом, тож динамік — на I2S1) з апаратним PDM -> PCM.
#include "config.h"
#include "mic.h"

#if !defined(NILKA_SIM) && NILKA_HAS_MIC

#include <driver/i2s_pdm.h>
#include <driver/i2s_std.h>

#include "audio_backend.h"
#include "oom.h"
#include "os.h"

#ifndef NILKA_MIC_RIGHT
#define NILKA_MIC_RIGHT 0 // вивід L/R мікрофона: 0 — на землі (лівий канал)
#endif

namespace nilka {
namespace mic {
namespace backend {

namespace {
i2s_chan_handle_t rx = nullptr;
} // namespace

#ifdef NILKA_MIC_ES8311
// Мікрофон за кодеком ES8311: звичайна I2S; кодек налаштовує audio_esp.cpp — після такту, він бере його з BCLK
bool begin() {
    if (!os::roomForScript(6 * 1024))
        return false;
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = 3;
    cc.dma_frame_num = 256; // 48 мс
    if (i2s_new_channel(&cc, nullptr, &rx) != ESP_OK) {
        rx = nullptr;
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
                .dout = I2S_GPIO_UNUSED,
                .din = gpio_num_t(NILKA_I2S_DIN),
                .invert_flags = {},
            },
    };
    if (audio::backend::micBegin() && i2s_channel_init_std_mode(rx, &sc) == ESP_OK && i2s_channel_enable(rx) == ESP_OK &&
        audio::backend::micBegin()) // удруге — вже з тактом
        return true;
    i2s_del_channel(rx);
    rx = nullptr;
    audio::backend::micEnd();
    return false;
}
#else
bool begin() {
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = 6;
    cc.dma_frame_num = 256; // ~96 мс
    if (i2s_new_channel(&cc, nullptr, &rx) != ESP_OK) {
        rx = nullptr;
        return false;
    }
    i2s_pdm_rx_config_t pc = {
        .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_PDM_RX_SLOT_PCM_FMT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {},
    };
    pc.clk_cfg.dn_sample_mode = I2S_PDM_DSR_16S; // такт 2.048 МГц: при 1.024 мікрофон іде в економний режим
    pc.slot_cfg.slot_mask = NILKA_MIC_RIGHT ? I2S_PDM_SLOT_RIGHT : I2S_PDM_SLOT_LEFT;
    pc.gpio_cfg.clk = gpio_num_t(NILKA_MIC_CLK);
    pc.gpio_cfg.din = gpio_num_t(NILKA_MIC_DATA);
    if (i2s_channel_init_pdm_rx_mode(rx, &pc) != ESP_OK || i2s_channel_enable(rx) != ESP_OK) {
        i2s_del_channel(rx);
        rx = nullptr;
        return false;
    }
    return true;
}
#endif

int read(int16_t* out, int n) {
    size_t got = 0;
    const esp_err_t e = i2s_channel_read(rx, out, size_t(n) * 2, &got, 200);
    if (e != ESP_OK && !(e == ESP_ERR_TIMEOUT && got))
        return -1;
#ifdef NILKA_MIC_ES8311 // кодек шле той самий звук в обох каналах, а «моно» драйвера на S3 їх не відкидає
    got /= 2;
    for (size_t i = 0; i < got / 2; i++)
        out[i] = out[i * 2];
#endif
    return int(got / 2);
}

void end() {
    i2s_channel_disable(rx);
    i2s_del_channel(rx);
    rx = nullptr;
    audio::backend::micEnd();
}

} // namespace backend
} // namespace mic
} // namespace nilka

#endif
