#pragma once
// Скидання налаштувань: усі наші простори prefs (keepWifi — крім "wifi": мережі й паролі), /flash/etc/fstab
// (/home знову /sd/home), Lua-сервіси (/etc/services.d). Файли користувача не чіпає. Після — перезавантажити.
namespace sys {

void factoryReset(bool keepWifi);

} // namespace sys
