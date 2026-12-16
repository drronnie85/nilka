#pragma once
// Послідовний порт для застосунків (Lua serial, GPS-модулі тощо). Один порт: на ESP — UART2 (UART1 на Knob зайнятий
// мостом BT). Піни за замовчуванням — роз'єм розширення плати (NILKA_EXT_UART_RX/TX); без них треба передати свої.
// Симулятор: вигаданий GPS-приймач — NMEA $GPGGA щосекунди (коло біля Києва).
#include <stddef.h>
#include <stdint.h>

namespace nilka {
namespace uart {

bool supported(); // у плати є піни за замовчуванням (роз'єм розширення); інакше begin() — лише зі своїми пінами
bool begin(uint32_t baud, int rx = -1, int tx = -1); // -1 — піни плати; false — немає пінів / помилка
void end();
bool isOpen();
bool usesPin(int gpio); // порт відкрито на цьому піні
size_t available();
int read(); // байт або -1
size_t read(uint8_t* buf, size_t n);
int peek(); // байт або -1
size_t write(const uint8_t* data, size_t n);
void flush();

} // namespace uart
} // namespace nilka
