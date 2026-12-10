// DRV2605(L) + LRA по I2C (Knob: та сама шина, що й тач CST816; EN підтягнутий до 3V3, TRIG — на землі).
// Автокалібрування на Knob не проходить ні як LRA (status 0xe8), ні як ERM (0xec), тож LRA працює без зворотного
// зв'язку на фіксованій частоті NILKA_VIBRO_LRA_HZ (на дотик підібрано 205 Гц: click/double/triple чітко різні).
// Підбирати інші режими — data/lua/vibro.lua через vibro._reg.
#include "vibro.h"
#include "config.h"

#if !defined(NILKA_SIM) && NILKA_HAS_VIBRO

#include <Wire.h>
#include <esp_timer.h>

#include "os.h"

namespace nilka {
namespace vibro {

namespace {
constexpr uint8_t ADDR = 0x5A;
enum Reg : uint8_t {
    STATUS = 0x00,
    MODE = 0x01,
    RTP = 0x02,
    LIBRARY = 0x03,
    WAVESEQ1 = 0x04,
    WAVESEQ2 = 0x05,
    GO = 0x0C,
    RATED_VOLTAGE = 0x16,
    OD_CLAMP = 0x17,
    FEEDBACK = 0x1A,
    CONTROL1 = 0x1B,
    CONTROL3 = 0x1D,
    OL_LRA_PERIOD = 0x20,
};
enum Mode : uint8_t { INTERNAL_TRIGGER = 0, REALTIME = 5 };

bool ok = false;
esp_timer_handle_t timer = nullptr;

bool wr(uint8_t reg, uint8_t v) {
    Wire.beginTransmission(ADDR);
    Wire.write(reg);
    Wire.write(v);
    return Wire.endTransmission() == 0;
}

int rd(uint8_t reg) {
    Wire.beginTransmission(ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(uint16_t(ADDR), size_t(1), true) != 1)
        return -1;
    return Wire.read();
}

void setupLra() {
    wr(LIBRARY, 6); // ефекти для LRA
    wr(RATED_VOLTAGE, 0x68); // ~1.8 В rms
    wr(OD_CLAMP, 0x89); // ~2.6 В пік
    wr(FEEDBACK, 0x80 | (2 << 4) | (1 << 2) | 2); // LRA | гальмо x3 | loop gain medium | BEMF gain 2
    wr(CONTROL1, 0x93); // типове
    wr(OL_LRA_PERIOD, uint8_t(1000000 / NILKA_VIBRO_LRA_HZ * 100 / 9846)); // крок 98.46 мкс
    wr(CONTROL3, 0x80 | 0x08 | 0x01); // RTP беззнакове | LRA_OPEN_LOOP
}

void stopNow(void* = nullptr) {
    wr(GO, 0);
    wr(RTP, 0);
    wr(MODE, INTERNAL_TRIGGER);
}
} // namespace

bool available() {
    return ok;
}

void begin() {
    Wire.begin(NILKA_VIBRO_SDA, NILKA_VIBRO_SCL, 400000); // якщо тач уже підняв шину — нічого не робить
    const int st = rd(STATUS);
    if (st < 0) {
        os::log("[vibro] DRV2605 not found\n");
        return;
    }
    wr(MODE, INTERNAL_TRIGGER); // з режиму очікування
    setupLra();
    const esp_timer_create_args_t a = {.callback = stopNow, .arg = nullptr, .dispatch_method = ESP_TIMER_TASK, .name = "vibro", .skip_unhandled_events = true};
    esp_timer_create(&a, &timer);
    ok = true;
    os::log("[vibro] DRV2605 id %d, LRA open loop %d Hz\n", st >> 5, NILKA_VIBRO_LRA_HZ);
}

int reg(uint8_t r, int value) {
    if (!ok)
        return -1;
    if (value >= 0)
        wr(r, uint8_t(value));
    return rd(r);
}

void play(int effect) {
    if (!ok || effect < 1 || effect > 123)
        return;
    esp_timer_stop(timer);
    wr(MODE, INTERNAL_TRIGGER);
    wr(WAVESEQ1, uint8_t(effect));
    wr(WAVESEQ2, 0);
    wr(GO, 1);
}

void pulse(uint32_t ms, int strength) {
    if (!ok || !ms)
        return;
    strength = strength < 0 ? 0 : strength > 100 ? 100 : strength;
    esp_timer_stop(timer);
    wr(RTP, uint8_t(strength * 255 / 100));
    wr(MODE, REALTIME);
    esp_timer_start_once(timer, uint64_t(ms) * 1000);
}

void stop() {
    if (!ok)
        return;
    esp_timer_stop(timer);
    stopNow();
}

} // namespace vibro
} // namespace nilka

#endif
