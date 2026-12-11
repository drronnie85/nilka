#pragma once
// Скидання налаштувань: усі наші простори prefs (keepWifi — крім "wifi": мережі й паролі), /flash/etc/fstab
// (/home знову /sd/home), автозапуск (/home/autorun). Файли користувача не чіпає. Після — перезавантажити.
namespace sys {

void factoryReset(bool keepWifi);

} // namespace sys
