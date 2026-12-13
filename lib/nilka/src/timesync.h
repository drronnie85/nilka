#pragma once
// Годинник: часовий пояс (POSIX TZ у prefs "clock"/"tz") і синхронізація через SNTP.
// begin() — при старті (застосувати пояс); start() — коли з'явилась мережа (сервіс network).
// До першої синхронізації час невідомий (valid() == false). Симулятор — час ПК.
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

} // namespace timesync
} // namespace nilka
