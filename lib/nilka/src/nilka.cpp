#include "nilka.h"
#include "os.h"

#include "sysinfo.h"
#include "tca8418_kbd.h"
#include "trackball.h"

namespace nilka {

Display display;
Backlight backlight;
Touch touch;
Encoder encoder;
Keys keys;
Input input;

int Display::width() const {
    return rot & 1 ? NILKA_DISPLAY_HEIGHT : NILKA_DISPLAY_WIDTH;
}
int Display::height() const {
    return rot & 1 ? NILKA_DISPLAY_WIDTH : NILKA_DISPLAY_HEIGHT;
}

void Display::setRotation(uint8_t r) {
    rot = r & 3;
    if (begun)
        applyRotation();
}

void Display::touchToLogical(int16_t& x, int16_t& y) const {
    constexpr int W = NILKA_DISPLAY_WIDTH, H = NILKA_DISPLAY_HEIGHT;
    const int16_t tx = x, ty = y;
    switch (rot) {
        case 1:
            x = ty;
            y = int16_t(W - 1 - tx);
            break;
        case 2:
            x = int16_t(W - 1 - tx);
            y = int16_t(H - 1 - ty);
            break;
        case 3:
            x = int16_t(H - 1 - ty);
            y = tx;
            break;
        default:
            break;
    }
}
bool Display::isRound() const {
    return NILKA_DISPLAY_ROUND;
}

void begin(size_t maxTransferBytes) {
    auto mem = [](const char* step) { os::log("[mem]   %-10s RAM %u KB free\n", step, unsigned(sys::freeHeap() / 1024)); };
    usbdrive::recover(); // після падіння з USB на OTG — повернути COM-порт (з перезапуском)
#if NILKA_HAS_DISPLAY
    backlight.begin();
    display.setRotation(uint8_t(prefs::getInt("display", "rot", 0))); // ui::setRotation
    display.begin(maxTransferBytes);
#else
    (void)maxTransferBytes;
#endif
#if NILKA_HAS_TOUCH
    if (!touch.begin())
        os::log("[nilka] touch not responding\n");
#endif
#if NILKA_HAS_TRACKBALL && !defined(NILKA_SIM)
    trackball::begin();
#endif
#if NILKA_HAS_TCA8418 && !defined(NILKA_SIM)
    tcakbd::begin();
#endif
#if NILKA_HAS_ENCODER
    encoder.begin();
#endif
#if NILKA_HAS_KEYS
    keys.begin();
#endif
#if NILKA_HAS_VIBRO
    vibro::begin(); // після тачу: спільна I2C-шина
#endif
    mem("display");
    input.begin();
    mem("input");
    fs::begin(); // після дисплея: на Лілці SD на його SPI-шині
    mem("fs");
    battery::begin();
    audio::begin();
    mem("audio");
    btaudio::begin();
    buzzer::begin(); // після audio: без справжнього баззера грає через нього
    timesync::begin();
    mem("bt");
    ext::begin(); // модуль розширення / власні піни
    mem("ext");
    os::log("[nilka] ready: %s %dx%d%s, reset: %s\n", NILKA_BOARD_NAME, NILKA_DISPLAY_WIDTH, NILKA_DISPLAY_HEIGHT, NILKA_DISPLAY_ROUND ? " round" : "", sys::resetReason());
}

} // namespace nilka
