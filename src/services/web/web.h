#pragma once
// Веб-сервіс (порт 80; у симуляторі — 127.0.0.1:80, зайнятий — 8080): поки що оновлення прошивки (OTA).
//   GET  /                — сторінка: інформація, завантаження firmware.bin
//   GET  /info            — JSON: ім'я, плата, версія, слот, IP, пам'ять
//   GET  /screenshot.png  — знімок екрана
//   POST /update          — сирий firmware.bin у тілі -> OTA -> перезапуск
// Пароль опційний (HTTP Basic, ім'я — будь-яке; prefs "web"/"pass"). Вимкнений за замовчуванням.
#include <string>

namespace web {

void begin();
void setEnabled(bool on); // запам'ятовується
bool enabled();
void setPassword(const std::string& pass);
bool hasPassword();
std::string password(); // показати в налаштуваннях ("" — без пароля)
std::string status(); // "Off", "Waiting for WiFi", "http://192.168.1.5", "Updating 42%"
int port();

} // namespace web
