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

void session() {
    SerialOutput out;
    shell::Terminal term(out, "root", "console"); // фізичний доступ — одразу root
    uint32_t lastInput = os::millis();
    out.print("\n");
    term.start();
    while (term.alive() && os::millis() - lastInput < IDLE_TIMEOUT_MS) {
        term.poll(); // кінець команди, фонові задачі, wall
        uint8_t buf[64];
        const size_t n = os::consoleRead(buf, sizeof(buf));
        if (n == 0) {
            if (term.busy())
                lastInput = os::millis();
            os::sleepMs(POLL_MS);
            continue;
        }
        lastInput = os::millis();
        for (size_t i = 0; i < n && term.alive(); i++)
            term.key(buf[i]);
    }
    out.print("\n[console closed - type anything to open again]\n");
}

void consoleTask(void*) {
    os::survive("console", session);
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
            if (!os::startTask("console", consoleTask, nullptr, NILKA_STACK(24 * 1024, 8 * 1024), 1, -1, true)) { // стек у PSRAM
                running = false; // пам'ять звільниться — спробуємо знову
                os::sleepMs(2000);
            }
        }
    }
}

} // namespace

void begin() {
#ifndef NILKA_SIM
    os::startTask("console watch", watchTask, nullptr, 3072, 1, -1, true); // 2 КБ переповнював запис у журнал, коли консоль не стартувала
#endif
}

} // namespace serialconsole
