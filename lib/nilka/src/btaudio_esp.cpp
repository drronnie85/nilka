// Канал до мосту btbridge: UART1 (Knob: TX GPIO38 -> ESP32 IO18, RX GPIO48 <- ESP32 IO23)
#include "btaudio_link.h"
#include "config.h"

#if !defined(NILKA_SIM) && NILKA_HAS_BTAUDIO

#include <Arduino.h>

namespace nilka {
namespace btaudio {
namespace link {

bool begin() {
    // Внутрішня RAM: від мосту — лише короткі події; до мосту PCM іде за кредитами (~1 КБ за раз), 3 Мбод
    // спорожнюють 4 КБ за ~13 мс — більший буфер лише тримав би RAM
    Serial1.setRxBufferSize(1024);
    Serial1.setTxBufferSize(4096);
    Serial1.begin(NILKA_BTLINK_BAUD, SERIAL_8N1, NILKA_BTLINK_RX, NILKA_BTLINK_TX);
    return true;
}

void end() {
    Serial1.end();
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
