#pragma once
// Скидання налаштувань — Lua-команда reset (вбудована /rom/bin/reset.lua): наші простори prefs (keepWifi — крім "wifi"), /etc/fstab, /etc/services.d.
// Файли користувача не чіпає.
namespace sys {

// Запустити скидання з перезавантаженням: з екраном — у модальній консолі (TerminalApp від root), без — у фоні
// (таск оболонки). false — не вдалося запустити
bool factoryReset(bool keepWifi);

} // namespace sys
