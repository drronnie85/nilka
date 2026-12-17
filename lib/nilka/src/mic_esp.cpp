// Цифровий мікрофон PDM на ESP32-S3: I2S0 (лише він уміє PDM на прийом, тож динамік — на I2S1) з апаратним PDM -> PCM.
#include "config.h"
#include "mic.h"

#if !defined(NILKA_SIM) && NILKA_HAS_MIC

#include <driver/i2s_pdm.h>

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

int read(int16_t* out, int n) {
    size_t got = 0;
    const esp_err_t e = i2s_channel_read(rx, out, size_t(n) * 2, &got, 200);
    return e == ESP_OK || (e == ESP_ERR_TIMEOUT && got) ? int(got / 2) : -1;
}

void end() {
    i2s_channel_disable(rx);
    i2s_del_channel(rx);
    rx = nullptr;
}

} // namespace backend
} // namespace mic
} // namespace nilka

#endif
