#pragma once
// Скидання налаштувань — Lua-команда reset (вбудована /rom/bin/reset.lua; та сама на /flash/bin
// чи /sd/bin перекриває): наші простори prefs (keepWifi — крім "wifi"), /etc/fstab, /etc/services.d.
// Файли користувача не чіпає.
namespace sys {

// Запустити скидання з перезавантаженням у фоні (таск оболонки). false — не вдалося запустити
bool factoryReset(bool keepWifi);

} // namespace sys
