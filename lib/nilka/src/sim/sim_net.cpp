#ifdef NILKA_SIM
// Сокети симулятора (winsock). Слухаємо лише 127.0.0.1 — без запиту брандмауера Windows.
#include <winsock2.h>
#include <ws2tcpip.h>

#include "../net.h"
#include "../os.h"

namespace nilka {
namespace net {

namespace {

void init() {
    static bool done = false;
    if (!done) {
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
        done = true;
    }
}

void nonBlocking(SOCKET s) {
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
}

} // namespace

int listenTcp(uint16_t port) {
    init();
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET)
        return -1;
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == SOCKET_ERROR || listen(s, 1) == SOCKET_ERROR) {
        closesocket(s);
        return -1;
    }
    nonBlocking(s);
    return int(s);
}

int accept(int server, std::string* peer) {
    sockaddr_in a = {};
    int len = sizeof(a);
    const SOCKET c = ::accept(SOCKET(server), reinterpret_cast<sockaddr*>(&a), &len);
    if (c == INVALID_SOCKET)
        return -1;
    nonBlocking(c);
    BOOL one = TRUE;
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
    if (peer) {
        char buf[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &a.sin_addr, buf, sizeof(buf));
        *peer = buf;
    }
    return int(c);
}

int recv(int sock, void* buf, size_t len) {
    const int n = ::recv(SOCKET(sock), static_cast<char*>(buf), int(len), 0);
    if (n > 0)
        return n;
    if (n == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK)
        return 0;
    return -1;
}

bool send(int sock, const void* data, size_t len, uint32_t timeoutMs) {
    const char* p = static_cast<const char*>(data);
    const uint32_t start = os::millis();
    while (len > 0) {
        const int n = ::send(SOCKET(sock), p, int(len), 0);
        if (n > 0) {
            p += n;
            len -= n;
        } else if (n == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
            if (os::millis() - start > timeoutMs)
                return false;
            os::sleepMs(5);
        } else {
            return false;
        }
    }
    return true;
}

void close(int sock) {
    if (sock >= 0)
        closesocket(SOCKET(sock));
}

uint16_t localPort(int sock) {
    sockaddr_in a = {};
    int len = sizeof(a);
    if (getsockname(SOCKET(sock), reinterpret_cast<sockaddr*>(&a), &len) != 0)
        return 0;
    return ntohs(a.sin_port);
}

std::string localIp(int sock) {
    sockaddr_in a = {};
    int len = sizeof(a);
    if (getsockname(SOCKET(sock), reinterpret_cast<sockaddr*>(&a), &len) != 0)
        return "";
    char buf[32];
    inet_ntop(AF_INET, &a.sin_addr, buf, sizeof(buf));
    return buf;
}

} // namespace net
} // namespace nilka

#endif // NILKA_SIM
