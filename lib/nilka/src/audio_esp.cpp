// Звук на ESP32-S3: I2S (стандартний Philips, стерео 16 біт) -> ЦАП/підсилювач плати.
#include "audio.h"
#include "audio_backend.h"
#include "config.h"

#if !defined(NILKA_SIM) && NILKA_HAS_AUDIO

#include <driver/gpio.h>
#include <driver/i2s_std.h>

#include "os.h"

namespace nilka {
namespace audio {
namespace backend {

namespace {
i2s_chan_handle_t tx = nullptr;
bool enabled = false;
} // namespace

void route(bool level) {
#if defined(NILKA_AUDIO_SEL_PIN) && NILKA_AUDIO_SEL_PIN >= 0
    gpio_set_level(gpio_num_t(NILKA_AUDIO_SEL_PIN), level ? 1 : 0);
    os::log("[audio] route pin %d = %d\n", NILKA_AUDIO_SEL_PIN, level ? 1 : 0);
#else
    (void)level;
#endif
}

bool begin() {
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
    if (i2s_new_channel(&cc, &tx, nullptr) != ESP_OK)
        return false;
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
    if (i2s_channel_init_std_mode(tx, &sc) != ESP_OK)
        return false;
    pause(false);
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
