#include "nilka.h"
#include "os.h"

namespace nilka {

Display display;
Backlight backlight;
Touch touch;
Encoder encoder;
Keys keys;
Input input;

int Display::width() const {
    return NILKA_DISPLAY_WIDTH;
}
int Display::height() const {
    return NILKA_DISPLAY_HEIGHT;
}
bool Display::isRound() const {
    return NILKA_DISPLAY_ROUND;
}

void begin(size_t maxTransferBytes) {
    backlight.begin();
    display.begin(maxTransferBytes);
#if NILKA_HAS_TOUCH
    if (!touch.begin())
        os::log("[nilka] touch: CST816 not responding\n");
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
    input.begin();
    fs::begin(); // після дисплея: на Лілці SD на його SPI-шині
    battery::begin();
    audio::begin();
    btaudio::begin();
    buzzer::begin(); // після audio: без справжнього баззера грає через нього
    timesync::begin();
    os::log("[nilka] ready: %s %dx%d%s, reset: %s\n", NILKA_BOARD_NAME, NILKA_DISPLAY_WIDTH, NILKA_DISPLAY_HEIGHT, NILKA_DISPLAY_ROUND ? " round" : "", sys::resetReason());
}

} // namespace nilka
