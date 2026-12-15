#pragma once
// SSH-сервер (порт 22; sim — 127.0.0.1, зайнятий — 2222): оболонка shell::Terminal, команди (ssh HOST CMD), SFTP, scp -O.
// Вхід — користувач ОС: пароль або ключ (ssh-ed25519, ecdsa-sha2-nistp256) з ~/.ssh/authorized_keys. До 3 сеансів.
#include <string>

namespace ssh {

constexpr int PORT = 22;

void begin();
void setEnabled(bool on); // запам'ятовується
bool enabled();
std::string status(); // як telnet::status

} // namespace ssh
