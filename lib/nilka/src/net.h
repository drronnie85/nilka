#pragma once
// Мінімальні TCP-сокети (BSD): ESP — lwIP, симулятор — winsock (слухає лише 127.0.0.1).
// Усі сокети неблокуючі. Дескриптор < 0 — немає/помилка.
#include <stddef.h>
#include <stdint.h>

#include <string>

namespace nilka {
namespace net {

int listenTcp(uint16_t port);
int accept(int server, std::string* peer = nullptr); // -1 — нікого
// >0 — прочитано байт, 0 — даних поки немає, -1 — з'єднання закрите або помилка
int recv(int sock, void* buf, size_t len);
// Надсилає все (чекає, поки буфер звільниться, до timeoutMs); false — помилка/таймаут
bool send(int sock, const void* data, size_t len, uint32_t timeoutMs = 3000);
void close(int sock);

} // namespace net
} // namespace nilka
