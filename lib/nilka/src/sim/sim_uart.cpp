// nilka::uart у симуляторі: вигаданий GPS-приймач. Щосекунди — речення NMEA $GPGGA (точка кружляє біля центру Києва),
// байти «надходять» зі швидкістю порту. Записане ігнорується.
#ifdef NILKA_SIM
#include "../uart.h"
#include "../os.h"

#include <math.h>
#include <stdio.h>

#include <mutex>
#include <string>

namespace nilka {
namespace uart {

namespace {
std::mutex mtx;
bool open = false;
uint32_t bytesPerSec = 960;
std::string pending; // ще не «прийняте»
std::string rx; // прийняте, чекає на read
uint32_t lastSentence = 0, lastFeed = 0;

} // namespace
std::string gga(uint32_t ms) { // і для вигаданого приймача на піні 5 модуля / P4 плати (sim_ext.cpp)
    const double t = ms / 1000.0;
    const double lat = 50.4501 + 0.002 * sin(t / 30), lon = 30.5234 + 0.003 * cos(t / 30);
    auto dm = [](double deg, int degDigits) {
        const int d = int(deg);
        char b[24];
        snprintf(b, sizeof(b), "%0*d%08.5f", degDigits, d, (deg - d) * 60);
        return std::string(b);
    };
    const uint32_t s = ms / 1000;
    char body[128];
    snprintf(body, sizeof(body), "GPGGA,%02u%02u%02u.00,%s,N,%s,E,1,08,0.9,180.0,M,0.0,M,,", unsigned(s / 3600 % 24),
             unsigned(s / 60 % 60), unsigned(s % 60), dm(lat, 2).c_str(), dm(lon, 3).c_str());
    uint8_t cs = 0;
    for (const char* p = body; *p; p++)
        cs ^= uint8_t(*p);
    char out[160];
    snprintf(out, sizeof(out), "$%s*%02X\r\n", body, cs);
    return out;
}

namespace {
// під mtx
void pump() {
    if (!open)
        return;
    const uint32_t now = os::millis();
    if (now - lastSentence >= 1000) {
        lastSentence = now;
        pending += gga(now);
    }
    size_t n = size_t(uint64_t(now - lastFeed) * bytesPerSec / 1000);
    if (n) {
        lastFeed = now;
        if (n > pending.size())
            n = pending.size();
        rx.append(pending, 0, n);
        pending.erase(0, n);
    }
    if (rx.size() > 4096)
        rx.erase(0, rx.size() - 4096);
}
} // namespace

bool begin(uint32_t baud, int, int) {
    std::lock_guard<std::mutex> l(mtx);
    open = true;
    bytesPerSec = baud / 10 ? baud / 10 : 1;
    pending.clear();
    rx.clear();
    lastSentence = lastFeed = os::millis();
    return true;
}

void end() {
    std::lock_guard<std::mutex> l(mtx);
    open = false;
}

bool supported() {
    return true; // вигаданий GPS
}

bool usesPin(int) {
    return false;
}

bool isOpen() {
    std::lock_guard<std::mutex> l(mtx);
    return open;
}

size_t available() {
    std::lock_guard<std::mutex> l(mtx);
    pump();
    return rx.size();
}

int read() {
    uint8_t b;
    return read(&b, 1) ? b : -1;
}

size_t read(uint8_t* buf, size_t n) {
    std::lock_guard<std::mutex> l(mtx);
    pump();
    if (n > rx.size())
        n = rx.size();
    rx.copy(reinterpret_cast<char*>(buf), n);
    rx.erase(0, n);
    return n;
}

int peek() {
    std::lock_guard<std::mutex> l(mtx);
    pump();
    return rx.empty() ? -1 : uint8_t(rx[0]);
}

size_t write(const uint8_t*, size_t n) {
    return n;
}

void flush() {
}

} // namespace uart
} // namespace nilka

#endif
