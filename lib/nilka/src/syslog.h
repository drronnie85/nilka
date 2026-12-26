#pragma once
// Системний лог (dmesg): усе, що йде через os::log (і ESP_LOGx), з часом від старту — "[   12.345] ...".
//   кільце поточного запуску — 32 КБ у PSRAM (найстаріше витісняється);
//   хвіст — ще й у RTC-пам'яті (ESP, ~3 КБ): переживає перезапуск без вимкнення живлення (panic, watchdog,
//   reboot) — previousBoot() після старту віддає останні рядки перед скиданням;
//   crashReport() — падіння попереднього запуску (ESP): причина, таск, стек викликів — з RTC-пам'яті, і coredump, якщо вліз у flash, стирається eraseCrash().
// /var/log (services/syslogd) дописує кільце у файл. Спільний код; ESP-частина — під #ifndef NILKA_SIM.
#include <stddef.h>
#include <stdint.h>

#include <string>

namespace nilka {
namespace syslog {

void write(const char* s, size_t n); // з os::log; потокобезпечно
// Дублювати лог у консоль (Serial / stdout симулятора). Після старту ОС вимикається — лог лише в dmesg
// (shell `dmesg -E` / `-D`; `dmesg -w` — стежити).
void setConsole(bool on);
bool console();
std::string read(); // поточний запуск (що вміщається в кільце)
void clear();
// Нове з позиції pos (лічильник байтів від старту): дописує в out, pos — на кінець. Витіснене — пропускається.
void readFrom(uint64_t& pos, std::string& out);
std::string previousBoot(); // "" — немає (вимкнення живлення, симулятор)
bool crashed(); // старт після panic / watchdog / brownout
std::string crashReport(); // "" — падіння не було; читає flash — з таску з внутрішнім стеком або через os::runInternal
void eraseCrash();

} // namespace syslog
} // namespace nilka
