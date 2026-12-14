#pragma once
// Годинник: часовий пояс (POSIX TZ у prefs "clock"/"tz") і синхронізація через SNTP.
// begin() — при старті (застосувати пояс); start() — коли з'явилась мережа (сервіс network).
// До першої синхронізації час невідомий (valid() == false). Симулятор — час ПК.
#include <stddef.h>
#include <stdint.h>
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

// Відомі пояси (Settings -> Дата й час, timedatectl): назва англійською (ключ перекладу) і POSIX TZ
struct Zone {
    const char* name;
    const char* tz;
};
inline const Zone* zones(size_t& count) {
    static const Zone Z[] = {
        {"Kyiv", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
        {"Warsaw", "CET-1CEST,M3.5.0,M10.5.0/3"},
        {"London", "GMT0BST,M3.5.0/1,M10.5.0"},
        {"UTC", "UTC0"},
        {"Istanbul", "<+03>-3"},
        {"Dubai", "<+04>-4"},
        {"Tokyo", "JST-9"},
        {"New York", "EST5EDT,M3.2.0,M11.1.0"},
        {"Chicago", "CST6CDT,M3.2.0,M11.1.0"},
        {"Seattle", "PST8PDT,M3.2.0,M11.1.0"},
    };
    count = sizeof(Z) / sizeof(Z[0]);
    return Z;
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
