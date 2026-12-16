#pragma once
// Точка налаштування WiFi для плат без екрана: своя WPA2-мережа «<ім'я пристрою>», DNS, що на все відповідає нашою
// адресою (телефон сам пропонує відкрити сторінку), і сторінка http://192.168.4.1 — вибір мережі й пароль.
//   GET /  сторінка;  GET /scan  JSON мереж;  GET /status  JSON стану;  POST /connect  ssid, pass, root (пароль root)
// Пароль точки загальновідомий (типовий), тож зміна мережі — лише з паролем root (users::checkRemote).
// Коли вмикати — вирішує сервіс network (setFallback / startSetup).
namespace portal {

void start(); // неблокуюче; повторно — нічого
void stop();
bool active();
bool busy(); // сторінкою щойно користувались (2 хв)

} // namespace portal
