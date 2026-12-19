#pragma once
// Годинник: часовий пояс (POSIX TZ у prefs "clock"/"tz") і синхронізація через SNTP.
// begin() — при старті (застосувати пояс); start() — коли з'явилась мережа (сервіс network).
// До першої синхронізації час невідомий (valid() == false). Симулятор — час ПК.
#include <stddef.h>
#include <stdint.h>
#include <ctype.h>
#include <time.h>

#include <string>

namespace nilka {
namespace timesync {

void begin();
void start(); // запустити SNTP (повторний виклик — без змін)
bool valid(); // час уже синхронізовано
bool local(struct tm& out); // місцевий час; false — ще невідомий
std::string timezone();
void setTimezone(const std::string& posixTz); // зберігає в prefs і застосовує
// Синхронізувати зараз з цим сервером (ntpdate): блокує до timeoutMs; offsetSec — на скільки зсунувся годинник.
// Потім фонова синхронізація — знову зі звичайних серверів. sim — нічого не змінює (час ПК), offset 0.
bool syncNow(const std::string& server, uint32_t timeoutMs, double* offsetSec);

// Відомі пояси (Параметри -> Пристрій -> Дата й час, timedatectl): назва англійською (ключ перекладу) і POSIX TZ
struct Zone {
    const char* name;
    const char* tz;
    const char* id; // IANA, як у /etc/timezone Linux
};
inline const Zone* zones(size_t& count) {
    static const Zone Z[] = {
        {"Kyiv", "EET-2EEST,M3.5.0/3,M10.5.0/4", "Europe/Kyiv"},
        {"Warsaw", "CET-1CEST,M3.5.0,M10.5.0/3", "Europe/Warsaw"},
        {"London", "GMT0BST,M3.5.0/1,M10.5.0", "Europe/London"},
        {"UTC", "UTC0", "Etc/UTC"},
        {"Istanbul", "<+03>-3", "Europe/Istanbul"},
        {"Dubai", "<+04>-4", "Asia/Dubai"},
        {"Tokyo", "JST-9", "Asia/Tokyo"},
        {"New York", "EST5EDT,M3.2.0,M11.1.0", "America/New_York"},
        {"Chicago", "CST6CDT,M3.2.0,M11.1.0", "America/Chicago"},
        {"Seattle", "PST8PDT,M3.2.0,M11.1.0", "America/Los_Angeles"},
    };
    count = sizeof(Z) / sizeof(Z[0]);
    return Z;
}
// Пояс за назвою ("Kyiv"), IANA ("Europe/Kyiv"; обидва без регістру) або POSIX TZ ("EET-2EEST,...", "<+03>-3", "UTC0":
// є цифра, без пробілів і керівних, до 64 символів) -> TZ; "" — не розпізнано
inline std::string resolveZone(const std::string& arg) {
    auto same = [](const std::string& a, const char* b) {
        size_t i = 0;
        for (; i < a.size() && b[i]; i++)
            if (tolower(uint8_t(a[i])) != tolower(uint8_t(b[i])))
                return false;
        return i == a.size() && !b[i];
    };
    size_t n;
    const Zone* z = zones(n);
    for (size_t i = 0; i < n; i++)
        if (same(arg, z[i].name) || same(arg, z[i].id))
            return z[i].tz;
    if (arg.empty() || arg.size() > 64 || arg.find_first_of("0123456789") == std::string::npos)
        return "";
    for (char c : arg)
        if (uint8_t(c) <= ' ' || uint8_t(c) >= 127)
            return "";
    return arg;
}
// Назва відомого поясу за TZ; nullptr — свій рядок TZ
inline const char* zoneName(const std::string& tz) {
    size_t n;
    const Zone* z = zones(n);
    for (size_t i = 0; i < n; i++)
        if (tz == z[i].tz)
            return z[i].name;
    return nullptr;
}

} // namespace timesync
} // namespace nilka
