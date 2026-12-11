#pragma once
// Мінімальні TCP-сокети (BSD): ESP — lwIP, симулятор — winsock (слухає лише 127.0.0.1).
// Усі сокети неблокуючі. Дескриптор < 0 — немає/помилка.
#include <stddef.h>
#include <stdint.h>

#include <string>

namespace nilka {
namespace net {

int listenTcp(uint16_t port); // 0 — будь-який вільний порт (див. localPort)
int accept(int server, std::string* peer = nullptr); // -1 — нікого
// >0 — прочитано байт, 0 — даних поки немає, -1 — з'єднання закрите або помилка
int recv(int sock, void* buf, size_t len);
// Надсилає все (чекає, поки буфер звільниться, до timeoutMs); false — помилка/таймаут
bool send(int sock, const void* data, size_t len, uint32_t timeoutMs = 3000);
void close(int sock);
// Локальна адреса сокета: порт (напр. після listenTcp(0)) і IP, на який підключився клієнт ("192.168.1.5")
uint16_t localPort(int sock);
std::string localIp(int sock);

} // namespace net
} // namespace nilka
