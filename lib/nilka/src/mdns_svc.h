#pragma once
// mDNS: пристрій видно як "<hostname>.local" (ім'я — wifi::hostname(), на кожному пристрої своє) і його сервіси
// (telnet, ftp, http) — для пошуку в мережі. (Файл не mdns.h: так зветься заголовок IDF.) sim — нічого.
#include <stdint.h>

#include <string>

namespace nilka {
namespace mdns {

bool begin(const std::string& hostname); // після підключення WiFi
void end();
// service — "_telnet", "_ftp", "_http"; proto — "_tcp"
void addService(const char* service, const char* proto, uint16_t port);
void removeService(const char* service, const char* proto);
bool running();

} // namespace mdns
} // namespace nilka
