// nilka::uart на ESP — HardwareSerial(2)
#ifndef NILKA_SIM
#include "uart.h"
#include "config.h"

#include <Arduino.h>

namespace nilka {
namespace uart {

namespace {
HardwareSerial port(2);
bool open = false;
int pinRx = -1, pinTx = -1;
} // namespace

bool begin(uint32_t baud, int rx, int tx) {
#ifdef NILKA_EXT_UART_RX
    if (rx < 0)
        rx = NILKA_EXT_UART_RX;
    if (tx < 0)
        tx = NILKA_EXT_UART_TX;
#endif
    if (rx < 0 && tx < 0)
        return false;
    if (open)
        port.end();
    port.setRxBufferSize(1024);
    port.begin(baud, SERIAL_8N1, rx, tx);
    open = true;
    pinRx = rx;
    pinTx = tx;
    return true;
}

bool usesPin(int gpio) {
    return open && gpio >= 0 && (gpio == pinRx || gpio == pinTx);
}

void end() {
    if (open)
        port.end();
    open = false;
}

bool supported() {
#ifdef NILKA_EXT_UART_RX
    return true;
#else
    return false;
#endif
}

bool isOpen() {
    return open;
}

size_t available() {
    return open ? size_t(port.available()) : 0;
}

int read() {
    return open ? port.read() : -1;
}

size_t read(uint8_t* buf, size_t n) {
    return open ? port.read(buf, n) : 0;
}

int peek() {
    return open ? port.peek() : -1;
}

size_t write(const uint8_t* data, size_t n) {
    return open ? port.write(data, n) : 0;
}

void flush() {
    if (open)
        port.flush();
}

} // namespace uart
} // namespace nilka

#endif
