// Канал до мосту btbridge: UART1 (Knob: TX GPIO38 -> ESP32 IO18, RX GPIO48 <- ESP32 IO23)
#include "btaudio_link.h"
#include "config.h"

#if !defined(NILKA_SIM) && NILKA_HAS_BTAUDIO

#include <Arduino.h>

namespace nilka {
namespace btaudio {
namespace link {

bool begin() {
    Serial1.setRxBufferSize(4096);
    Serial1.setTxBufferSize(16384);
    Serial1.begin(NILKA_BTLINK_BAUD, SERIAL_8N1, NILKA_BTLINK_RX, NILKA_BTLINK_TX);
    return true;
}

void write(const uint8_t* data, size_t n) {
    Serial1.write(data, n);
}

size_t read(uint8_t* data, size_t max) {
    const int n = Serial1.read(data, max);
    return n > 0 ? size_t(n) : 0;
}

} // namespace link
} // namespace btaudio
} // namespace nilka

#endif
