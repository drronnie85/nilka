#include "syslog.h"

#include <stdio.h>
#include <string.h>

#include <atomic>
#include <mutex>

#include "os.h"

#ifndef NILKA_SIM
#include <esp_attr.h>
#include <esp_core_dump.h>
#include <esp_log.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#endif

namespace nilka {
namespace syslog {

namespace {

constexpr size_t RING = 32 * 1024;

char* ring = nullptr; // PSRAM
uint64_t total = 0; // байтів записано від старту (позиція кінця)
bool lineStart = true;
std::string prev; // хвіст попереднього запуску (з RTC)
std::once_flag initOnce;

#ifndef NILKA_SIM
constexpr uint32_t RTC_MAGIC = 0x6E6C6F67; // "nlog"
constexpr size_t RTC_SIZE = 3072;
struct RtcLog {
    uint32_t magic;
    uint32_t head; // наступна позиція запису
    uint32_t len; // заповнено (<= RTC_SIZE)
    char buf[RTC_SIZE];
};
RTC_NOINIT_ATTR RtcLog rtc;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
struct Guard {
    Guard() {
        portENTER_CRITICAL_SAFE(&mux);
    }
    ~Guard() {
        portEXIT_CRITICAL_SAFE(&mux);
    }
};

vprintf_like_t idfVprintf = nullptr; // оригінальний вивід ESP_LOGx (UART/USB)
int idfLog(const char* fmt, va_list ap) {
    char buf[256];
    va_list ap2;
    va_copy(ap2, ap);
    const int n = vsnprintf(buf, sizeof(buf), fmt, ap2);
    va_end(ap2);
    if (n > 0)
        write(buf, size_t(n) < sizeof(buf) ? size_t(n) : sizeof(buf) - 1);
    return idfVprintf && console() ? idfVprintf(fmt, ap) : n;
}
#else
std::mutex mtx;
struct Guard {
    Guard() {
        mtx.lock();
    }
    ~Guard() {
        mtx.unlock();
    }
};
#endif

std::atomic<bool> consoleOn{true};

void init() {
    ring = static_cast<char*>(os::reallocLarge(nullptr, RING));
#ifndef NILKA_SIM
    if (rtc.magic == RTC_MAGIC && rtc.len <= RTC_SIZE && rtc.head < RTC_SIZE) {
        const size_t start = rtc.len < RTC_SIZE ? 0 : rtc.head;
        prev.reserve(rtc.len);
        for (size_t i = 0; i < rtc.len; i++)
            prev += rtc.buf[(start + i) % RTC_SIZE];
        // Обрізаний перший рядок — геть
        const size_t nl = rtc.len == RTC_SIZE ? prev.find('\n') : std::string::npos;
        if (nl != std::string::npos)
            prev.erase(0, nl + 1);
    }
    rtc.magic = RTC_MAGIC;
    rtc.head = 0;
    rtc.len = 0;
    idfVprintf = esp_log_set_vprintf(idfLog);
#endif
}

// Під Guard: один байт у кільце (і RTC)
inline void put(char c) {
    if (ring)
        ring[total % RING] = c;
    total++;
#ifndef NILKA_SIM
    rtc.buf[rtc.head] = c;
    rtc.head = (rtc.head + 1) % RTC_SIZE;
    if (rtc.len < RTC_SIZE)
        rtc.len++;
#endif
}

} // namespace

void setConsole(bool on) {
    consoleOn = on;
}

bool console() {
    return consoleOn;
}

void write(const char* s, size_t n) {
    std::call_once(initOnce, init);
    char stamp[24];
    const uint32_t ms = os::millis();
    const int sl = snprintf(stamp, sizeof(stamp), "[%5u.%03u] ", unsigned(ms / 1000), unsigned(ms % 1000));
    Guard g;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\r')
            continue;
        if (lineStart)
            for (int k = 0; k < sl; k++)
                put(stamp[k]);
        put(s[i]);
        lineStart = s[i] == '\n';
    }
}

std::string read() {
    uint64_t pos = 0;
    std::string out;
    readFrom(pos, out);
    return out;
}

void readFrom(uint64_t& pos, std::string& out) {
    std::call_once(initOnce, init);
    if (!ring)
        return;
    // Копія під замком шматками (у критичній секції — без виділень пам'яті: резерв заздалегідь)
    uint64_t end;
    {
        Guard g;
        end = total;
    }
    if (pos > end)
        pos = end;
    if (end - pos > RING)
        pos = end - RING;
    const size_t want = size_t(end - pos);
    const size_t base = out.size();
    out.resize(base + want);
    {
        Guard g;
        // За час resize могли дописати: беремо рівно [pos, pos+want), якщо воно ще в кільці
        if (total - pos > RING) {
            const uint64_t lost = total - pos - RING;
            pos += lost;
        }
        size_t got = 0;
        while (got < want && pos + got < total) {
            out[base + got] = ring[(pos + got) % RING];
            got++;
        }
        out.resize(base + got);
        pos += got;
    }
}

void clear() {
    std::call_once(initOnce, init);
    Guard g;
    // Позиції лишаються монотонними (readFrom у файл не повторює старе): просто «забути» зміст
    if (ring)
        memset(ring, 0, RING);
}

std::string previousBoot() {
    std::call_once(initOnce, init);
    return prev;
}

bool crashed() {
#ifndef NILKA_SIM
    switch (esp_reset_reason()) {
        case ESP_RST_PANIC:
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:
        case ESP_RST_BROWNOUT:
            return true;
        default:
            return false;
    }
#else
    return false;
#endif
}

std::string crashReport() {
#ifndef NILKA_SIM
    size_t addr = 0, size = 0;
    if (esp_core_dump_image_get(&addr, &size) != ESP_OK || size == 0)
        return "";
    std::string r;
    char b[160];
    char reason[200] = "";
    if (esp_core_dump_get_panic_reason(reason, sizeof(reason)) == ESP_OK) {
        r += "panic: ";
        r += reason;
        r += "\n";
    }
    auto* s = static_cast<esp_core_dump_summary_t*>(os::reallocLarge(nullptr, sizeof(esp_core_dump_summary_t)));
    if (s && esp_core_dump_get_summary(s) == ESP_OK) {
        snprintf(b, sizeof(b), "task: %.16s  pc: 0x%08x  cause: %u  vaddr: 0x%08x\n", s->exc_task, unsigned(s->exc_pc),
                 unsigned(s->ex_info.exc_cause), unsigned(s->ex_info.exc_vaddr));
        r += b;
        r += "backtrace:";
        for (uint32_t i = 0; i < s->exc_bt_info.depth && i < 16; i++) {
            snprintf(b, sizeof(b), " 0x%08x", unsigned(s->exc_bt_info.bt[i]));
            r += b;
        }
        r += s->exc_bt_info.corrupted ? " (corrupted)\n" : "\n";
        snprintf(b, sizeof(b), "elf sha256: %.16s\n", reinterpret_cast<const char*>(s->app_elf_sha256));
        r += b;
    }
    if (s)
        os::reallocLarge(s, 0);
    if (r.empty())
        r = "coredump present, can't parse\n";
    return r;
#else
    return "";
#endif
}

void eraseCrash() {
#ifndef NILKA_SIM
    esp_core_dump_image_erase();
#endif
}

} // namespace syslog
} // namespace nilka
