#pragma once
// Планувальник: /etc/crontab як у Linux — "ХВ ГОД ДЕНЬ МІС ДЕНЬ_ТИЖНЯ КОМАНДА" (* , - /N; неділя — 0 або 7),
// @reboot @hourly @daily @weekly @monthly, рядки NAME=VALUE — змінні для команд, # — коментар.
// Команда — фонова оболонка (shell::jobs, видно в ps як "cron"), вивід — у системний лог.
// Час має бути синхронізований (SNTP); @reboot — одразу після старту. Таблиця перечитується щохвилини.
#include <string>

namespace cron {

constexpr const char* TABLE = "/etc/crontab";

void begin();
void setEnabled(bool on); // prefs "cron"/"enabled", за замовчуванням увімкнено
bool enabled();
std::string status(); // "3 entries", "no /etc/crontab", "waiting for time sync"

} // namespace cron
