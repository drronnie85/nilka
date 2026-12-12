#ifdef NILKA_SIM
// Сокети симулятора (winsock). Слухаємо лише 127.0.0.1 — без запиту брандмауера Windows.
#include <winsock2.h>
#include <ws2tcpip.h>
// після winsock
#include <iphlpapi.h>
#include <icmpapi.h>

#include <stdio.h>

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

int listenTcp(uint16_t port, int backlog) {
    init();
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET)
        return -1;
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == SOCKET_ERROR || listen(s, backlog) == SOCKET_ERROR) {
        closesocket(s);
        return -1;
    }
    nonBlocking(s);
    return int(s);
}

int connectTcp(const std::string& host, uint16_t port, uint32_t timeoutMs, std::string* err) {
    auto fail = [err](const char* e) {
        if (err)
            *err = e;
        return -1;
    };
    init();
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    char portStr[8];
    snprintf(portStr, sizeof(portStr), "%u", unsigned(port));
    if (getaddrinfo(host.c_str(), portStr, &hints, &res) != 0 || !res)
        return fail("host not found");
    init();
    const SOCKET s0 = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    const int s = s0 == INVALID_SOCKET ? -1 : int(s0);
    if (s < 0) {
        freeaddrinfo(res);
        return fail("socket() failed");
    }
    nonBlocking(SOCKET(s));
    const int r = ::connect(SOCKET(s), res->ai_addr, int(res->ai_addrlen));
    freeaddrinfo(res);
    if (r != 0 && WSAGetLastError() != WSAEWOULDBLOCK) {
        closesocket(SOCKET(s));
        return fail("connect failed");
    }
    if (r != 0) {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(SOCKET(s), &w);
        timeval tv = {long(timeoutMs / 1000), long((timeoutMs % 1000) * 1000)};
        if (select(s + 1, nullptr, &w, nullptr, &tv) <= 0) {
            closesocket(SOCKET(s));
            return fail("timeout");
        }
        int so = 0;
        int sl = sizeof(so);
        getsockopt(SOCKET(s), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so), &sl);
        if (so != 0) {
            closesocket(SOCKET(s));
            return fail("connection refused");
        }
    }
    BOOL one = TRUE;
    setsockopt(SOCKET(s), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
    return s;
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

std::string resolve(const std::string& host) {
    init();
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res)
        return "";
    char buf[32];
    inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr, buf, sizeof(buf));
    freeaddrinfo(res);
    return buf;
}

int ping(const std::string& ip, uint32_t timeoutMs, int* ttl) {
    init();
    IN_ADDR a;
    if (inet_pton(AF_INET, ip.c_str(), &a) != 1)
        return -1;
    HANDLE h = IcmpCreateFile();
    if (h == INVALID_HANDLE_VALUE)
        return -1;
    char data[32] = "nilka ping";
    char reply[sizeof(ICMP_ECHO_REPLY) + sizeof(data) + 64];
    const DWORD n = IcmpSendEcho(h, a.S_un.S_addr, data, sizeof(data), nullptr, reply, sizeof(reply), timeoutMs);
    IcmpCloseHandle(h);
    if (n == 0)
        return -1;
    const auto* r = reinterpret_cast<ICMP_ECHO_REPLY*>(reply);
    if (r->Status != IP_SUCCESS)
        return -1;
    if (ttl)
        *ttl = r->Options.Ttl;
    return int(r->RoundTripTime);
}

} // namespace net
} // namespace nilka

#endif // NILKA_SIM
