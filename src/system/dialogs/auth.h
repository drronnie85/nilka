#pragma once
// Авторизація системних дій з екрана (як polkit / sudo): сам інтерфейс працює як root, тож дії, що в консолі
// потребують root (пакети, мережа, сервіси, пристрої, користувачі, дата, скидання, форматування...), загорнуті в
// requireAdmin. Користувач сеансу з sudo (nilka) — одразу; без sudo (mira) — пароль root, запам'ятовується на 5 хв
// (до виходу).
//
//   ui::requireAdmin([] { ui::AppManager::open(new UsbDriveApp()); });
#include <functional>

#include "system/widgets/menu.h"

namespace ui {

void requireAdmin(std::function<void()> action); // action — після закриття діалогу (ui::post)
Menu::Callback adminOnly(Menu::Callback cb); // обгортка для пункту меню
void forgetAdmin(); // вихід / новий сеанс — забути пароль
bool adminGranted(); // пустить без пароля: сеанс із sudo або пароль root нещодавно вводили
void grantAdmin(); // пароль root щойно перевірили (Lua ui.require_admin) — запам'ятати на 5 хв

} // namespace ui
