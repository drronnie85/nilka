#pragma once
// Вхід в інтерфейс: хто користується пристроєм (users::session()).
// Старт: автовхід (Settings -> Користувачі -> Автовхід, за замовчуванням nilka) — одразу лаунчер; вимкнено — екран
// входу: список увімкнених користувачів -> пароль. «Вийти» (Settings -> Користувачі) — знову екран входу.
#include <functional>
#include <string>

namespace ui {
class App;
}

namespace login {

// Іконка користувача для меню: ~/.face або типова (root — ⚠, решта — будинок); вимкнений — ✕
std::string iconOf(const std::string& name);
// Заголовок лаунчера: "<символ> ім'я" того, хто на екрані (картинку в заголовок не ставимо — лише ім'я)
std::string sessionTitle();
// Вибір іконки (символи + картинка з файлу + типова); done — після зміни
ui::App* makeIconPicker(const std::string& name, std::function<void()> done);

void start(); // при старті ОС (під ui::Lock): лаунчер або екран входу
void logout(); // завершити сеанс інтерфейсу -> екран входу
void changeUser(); // вибір користувача поверх поточного (з «назад»); успішний вхід — новий сеанс

} // namespace login
