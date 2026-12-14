#pragma once
// Telnet-сервер (порт 23) з оболонкою shell::Shell, до 3 сеансів. Слухає, коли увімкнений і є WiFi
// (у симуляторі — завжди, на 127.0.0.1). Вхід — користувач і пароль (src/system/users).
#include <string>

namespace telnet {

constexpr int PORT = 23;

void begin();
void setEnabled(bool on); // запам'ятовується
bool enabled();
std::string status(); // для UI: "Off", "Waiting for WiFi", "telnet 192.168.1.5", "Client 192.168.1.10"

} // namespace telnet
