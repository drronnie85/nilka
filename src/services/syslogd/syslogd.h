#pragma once
// Журнали у /var/log (як syslogd): кільце nilka::syslog (усе з os::log) раз на кілька секунд дописується в
// /var/log/messages (понад 256 КБ — у messages.1, старий стирається); на старті — рядок «boot».
// Старт після падіння (panic / watchdog / brownout) або є coredump у flash -> /var/log/crash.log: причина, таск,
// PC і backtrace з coredump, останні рядки логу перед скиданням (RTC); coredump стирається; ui::notify.
// dmesg (shell) — кільце поточного запуску, dmesg -p — хвіст попереднього.
namespace syslogd {

constexpr const char* MESSAGES = "/var/log/messages";
constexpr const char* CRASH = "/var/log/crash.log";

void begin(); // після fs (nilka::begin) і ui

} // namespace syslogd
