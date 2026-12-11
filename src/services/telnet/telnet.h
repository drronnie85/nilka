#pragma once
// Telnet-сервер (порт 23) з оболонкою shell::Shell. Один клієнт одночасно.
// Вимкнений за замовчуванням; слухає, коли увімкнений і є WiFi (у симуляторі — завжди, на 127.0.0.1).
// Пароль опційний (prefs "telnet"/"pass", зберігається відкрито); порожній — без пароля.
#include <string>

namespace telnet {

constexpr int PORT = 23;

void begin();
void setEnabled(bool on); // запам'ятовується
bool enabled();
void setPassword(const std::string& pass);
bool hasPassword();
std::string password(); // показати в налаштуваннях ("" — без пароля)
std::string status(); // для UI: "Off", "Waiting for WiFi", "telnet 192.168.1.5", "Client 192.168.1.10"

} // namespace telnet
