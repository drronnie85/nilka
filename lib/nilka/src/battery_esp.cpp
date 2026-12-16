#include "battery.h"
#include "config.h"
#include "os.h"
#include "usbdrive.h"

#if !defined(NILKA_SIM)

#include <Arduino.h>
#include <HWCDC.h>

#include <algorithm>

namespace nilka {
namespace battery {

namespace {
// Vbat = Vadc * MUL / DIV. АЦП (11 дБ) міряє до ~3.1 В.
constexpr int EMPTY_MV = 3200;
constexpr int FULL_MV = 4100;
constexpr int EXTERNAL_MV = 4400; // вище — не батарея, а USB
} // namespace

void begin() {
#if NILKA_BATTERY_PIN >= 0
    pinMode(NILKA_BATTERY_PIN, INPUT_PULLDOWN); // без батареї — 0
#endif
}

int millivolts() {
#if NILKA_BATTERY_PIN >= 0
    // АЦП Arduino не любить одночасних читань з різних тасків (статусбар і системні звуки):
    // "adc_oneshot_get_calibrated_result failed"
    static os::RecursiveMutex* mtx = new os::RecursiveMutex();
    constexpr int N = 15;
    uint32_t v[N];
    mtx->lock();
    for (int i = 0; i < N; i++)
        v[i] = analogReadMilliVolts(NILKA_BATTERY_PIN);
    mtx->unlock();
    std::nth_element(v, v + N / 2, v + N); // медіана — проти шуму АЦП
    const uint32_t adc = v[N / 2];
    if (adc < 500)
        return 0; // не під'єднана
    return int(adc * NILKA_BATTERY_MUL / NILKA_BATTERY_DIV);
#else
    return 0;
#endif
}

bool computer() {
    const usbdrive::State s = usbdrive::state(); // USB зайнятий TinyUSB — контролер Serial/JTAG хоста не бачить
    if (s == usbdrive::State::Waiting || s == usbdrive::State::Connected)
        return true;
#if ARDUINO_USB_MODE
    // Лінії USB на АЦП немає (Лілка міряє лише батарею) — питаємо USB-контролер: хост шле SOF щомілісекунди.
    // Тож видно комп'ютер, а зарядку без даних — ні. Під час запису у flash SOF губиться — перепитати.
    for (int i = 0; i < 3; i++) {
        if (HWCDC::isPlugged())
            return true;
        os::sleepMs(5);
    }
#endif
    return false;
}

bool external() {
    return millivolts() > EXTERNAL_MV || computer();
}

int level() {
    const int mv = millivolts();
    if (mv <= 0)
        return -1;
    if (mv > EXTERNAL_MV)
        return 100; // від USB — рівень невідомий, показуємо повну
    const int l = (mv - EMPTY_MV) * 100 / (FULL_MV - EMPTY_MV);
    return l < 0 ? 0 : (l > 100 ? 100 : l);
}

} // namespace battery
} // namespace nilka

#endif
