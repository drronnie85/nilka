#pragma once
// Мінімальні TCP-сокети (BSD): ESP — lwIP, симулятор — winsock (слухає лише 127.0.0.1).
// Усі сокети неблокуючі. Дескриптор < 0 — немає/помилка.
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace nilka {
namespace net {

int listenTcp(uint16_t port, int backlog = 1); // 0 — будь-який вільний порт (див. localPort)
// Клієнт: ім'я або IP, чекає підключення до timeoutMs; -1 і err — помилка. Сокет неблокуючий, як і решта.
int connectTcp(const std::string& host, uint16_t port, uint32_t timeoutMs = 5000, std::string* err = nullptr);
// Застосункам (os::appTag) адреси самого пристрою закриті: там консоль, SSH і веб із паролями користувача.
// true — host веде на цей пристрій (з таску застосунку; решті — завжди false)
bool ownAddress(const std::string& host);
int accept(int server, std::string* peer = nullptr); // -1 — нікого
// >0 — прочитано байт, 0 — даних поки немає, -1 — з'єднання закрите або помилка
int recv(int sock, void* buf, size_t len);
// Надсилає все (чекає, поки буфер звільниться, до timeoutMs); false — помилка/таймаут
bool send(int sock, const void* data, size_t len, uint32_t timeoutMs = 3000);
void close(int sock);
// Локальна адреса сокета: порт (напр. після listenTcp(0)) і IP, на який підключився клієнт ("192.168.1.5")
uint16_t localPort(int sock);
std::string localIp(int sock);

// UDP (неблокуюче). Адреса — у порядку байт мережі, щоб відповісти тому самому
struct UdpPeer {
    uint32_t ip = 0;
    uint16_t port = 0;
};
int listenUdp(uint16_t port);
int recvFrom(int sock, void* buf, size_t len, UdpPeer& from); // > 0 — байт, 0 — нічого
bool sendTo(int sock, const void* data, size_t len, const UdpPeer& to);

// IPv4-адреса за іменем (DNS); "" — не знайдено
std::string resolve(const std::string& host);
// Один ping (ICMP echo) на IPv4-адресу: час відповіді в мс; -1 — немає відповіді за timeoutMs. ttl — TTL відповіді
int ping(const std::string& ip, uint32_t timeoutMs = 1000, int* ttl = nullptr);
// traceroute: ICMP echo з малим TTL -> хто відповів ("" — ніхто за timeoutMs), час і чи це вже сама ціль
std::string trace(const std::string& ip, int ttl, uint32_t timeoutMs, int& rtt, bool& reached);

// TCP-з'єднання пристрою (netstat); у симуляторі — лише цього процесу
struct Connection {
    std::string localIp, remoteIp;
    uint16_t localPort, remotePort;
    const char* state; // "LISTEN", "ESTABLISHED", ...
};
std::vector<Connection> connections();

} // namespace net
} // namespace nilka
