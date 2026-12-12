#include "serialconsole.h"

#include <nilka.h>

#include <atomic>

#include "system/shell/terminal.h"

namespace serialconsole {

namespace {

namespace os = nilka::os;

constexpr uint32_t POLL_MS = 20;
constexpr uint32_t IDLE_TIMEOUT_MS = 15 * 60 * 1000;

std::atomic<bool> running{false};

// Вивід: \n -> \r\n (монітори COM-порту чекають CRLF)
class SerialOutput : public shell::Output {
public:
    void write(const char* s, size_t n) override {
        size_t from = 0;
        for (size_t i = 0; i < n; i++) {
            if (s[i] == '\n') {
                os::consoleWrite(s + from, i - from);
                os::consoleWrite("\r\n", 2);
                from = i + 1;
            }
        }
        os::consoleWrite(s + from, n - from);
    }
};

void consoleTask(void*) {
    SerialOutput out;
    shell::Terminal term(out, nullptr, "console");
    uint32_t lastInput = os::millis();
    // Ввід під час команди (^C, інтерактивні Lua-програми)
    term.shell().setInput([&](uint8_t* b, size_t max) {
        const size_t n = os::consoleRead(b, max);
        if (n)
            lastInput = os::millis();
        return int(n);
    });
    out.print("\n");
    term.start();
    while (term.alive() && os::millis() - lastInput < IDLE_TIMEOUT_MS) {
        uint8_t buf[64];
        const size_t n = os::consoleRead(buf, sizeof(buf));
        if (n == 0) {
            os::sleepMs(POLL_MS);
            continue;
        }
        lastInput = os::millis();
        for (size_t i = 0; i < n && term.alive(); i++)
            term.key(buf[i]);
    }
    out.print("\n[console closed - type anything to open again]\n");
    running = false;
}

// Сторож: стек у PSRAM (нічого не пише у flash), лише перевіряє, чи є введення
void watchTask(void*) {
    for (;;) {
        os::sleepMs(200);
        if (running)
            continue;
        if (os::consoleAvailable()) {
            running = true;
            // Стек: shell + fs + Lua (парсер рекурсивний) — як у telnet; внутрішня RAM (пише у flash)
            os::startTask("console", consoleTask, nullptr, 24 * 1024, 1, -1, true); // стек у PSRAM
        }
    }
}

} // namespace

void begin() {
#ifndef NILKA_SIM
    os::startTask("console watch", watchTask, nullptr, 2048, 1, -1, true);
#endif
}

} // namespace serialconsole
