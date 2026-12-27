#pragma once
// Сервіс мережі: політика над nilka::wifi.
//   - пам'ятає, чи увімкнено WiFi, і паролі мереж, до яких вдалося підключитись (prefs "wifi")
//   - при старті й після обриву сам перепідключається до останньої мережі (з наростаючою паузою)
// Фоновий таск опитує стан раз на 500 мс. Функції можна викликати з будь-якого потоку.
#include <nilka.h>

#include <string>

namespace network {

void begin();

void setEnabled(bool on); // запам'ятовується
bool enabled();
// Вимкнути радіо на час однієї програми (плати без PSRAM: драйвер займає ~45 КБ) і ввімкнути назад; не запам'ятовується
void suspend(bool on);

// Підключитись; пароль збережеться, якщо підключення вдасться
void connect(const std::string& ssid, const std::string& password);
// Підключитись зі збереженим паролем; false — пароля немає
bool connectSaved(const std::string& ssid);
void disconnect(); // і не перепідключатись, доки не попросять

bool isSaved(const std::string& ssid);
void forget(const std::string& ssid);

// Поки true — без автопідключення (напр., поки відкрито сканування в налаштуваннях)
void holdAutoConnect(bool hold);
// Ім'я пристрою в мережі (DHCP, mDNS "<ім'я>.local"); prefs "wifi"/"host", "" — nilka-xxxxxx за MAC
// Ім'я — RFC 1123: 1..32 символи [A-Za-z0-9-], не з '-' на краях ("" — типове); інше відхиляється (false)
bool setHostname(const std::string& name);
bool validHostname(const std::string& name);
// Потужність передавача, дБм*4 (0 — за замовчуванням); prefs "wifi"/"txpower"
void setTxPower(int quarterDbm);
int txPower();
// Точка налаштування (services/portal): своя WPA2-мережа «<ім'я>» зі сторінкою вибору WiFi.
//   setFallback — піднімати її самостійно, коли мережі немає (немає збереженої — одразу, не підключається — за хвилину), і
//   прибирати після підключення. Типово — лише на платах без екрана (решта має меню); prefs "wifi"/"fallback".
//   startSetup / stopSetup — вручну, на будь-якій платі (вмикає WiFi; діє до підключення, stopSetup або перезапуску).
void setFallback(bool on);
bool fallback();
void startSetup();
void stopSetup();
constexpr const char* DEFAULT_AP_PASSWORD = "nilka-setup";
std::string apPassword(); // prefs "wifi"/"appass"
bool setApPassword(const std::string& p); // 8..63 символи, "" — типовий; інше — false. Діє з наступного запуску точки
// Оголосити mDNS заново (ім'я, увімкнені сервіси telnet/ftp/web); викликають сервіси при зміні
void announce();

} // namespace network
