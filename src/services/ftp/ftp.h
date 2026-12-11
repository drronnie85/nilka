#pragma once
// FTP-сервер (порт 21): корінь "/" — папки flash і sd (як у shell). Один клієнт, лише пасивний режим (PASV/EPSV).
// Вимкнений за замовчуванням; слухає, коли увімкнений і є WiFi (у симуляторі — завжди, на 127.0.0.1).
// Ім'я користувача — будь-яке; пароль опційний (prefs "ftp"/"pass", зберігається відкрито), порожній — без пароля.
// FTP не шифрує нічого (і пароль) — лише для домашньої мережі.
#include <string>

namespace ftp {

constexpr int PORT = 21;

void begin();
void setEnabled(bool on); // запам'ятовується
bool enabled();
void setPassword(const std::string& pass);
bool hasPassword();
std::string password(); // показати в налаштуваннях ("" — без пароля)
std::string status(); // для UI: "Off", "Waiting for WiFi", "ftp://192.168.1.5", "Client 192.168.1.10"

} // namespace ftp
