#ifndef NILKA_SIM
#include <errno.h>
#include <fcntl.h>
#include <lwip/inet.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#include <stdio.h>
#include <string.h>

#include "net.h"
#include "os.h"

namespace nilka {
namespace net {

namespace {

void nonBlocking(int s) {
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
}

} // namespace

int listenTcp(uint16_t port, int backlog) {
    const int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0)
        return -1;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0 || listen(s, backlog) < 0) {
        ::close(s);
        return -1;
    }
    nonBlocking(s);
    return s;
}

int connectTcp(const std::string& host, uint16_t port, uint32_t timeoutMs, std::string* err) {
    auto fail = [err](const char* e) {
        if (err)
            *err = e;
        return -1;
    };
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    char portStr[8];
    snprintf(portStr, sizeof(portStr), "%u", unsigned(port));
    if (getaddrinfo(host.c_str(), portStr, &hints, &res) != 0 || !res)
        return fail("host not found");
    const int s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s < 0) {
        freeaddrinfo(res);
        return fail("socket() failed");
    }
    nonBlocking(s);
    const int r = ::connect(s, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (r != 0 && errno != EINPROGRESS) {
        ::close(s);
        return fail("connect failed");
    }
    if (r != 0) {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(s, &w);
        timeval tv = {long(timeoutMs / 1000), long((timeoutMs % 1000) * 1000)};
        if (select(s + 1, nullptr, &w, nullptr, &tv) <= 0) {
            ::close(s);
            return fail("timeout");
        }
        int so = 0;
        socklen_t sl = sizeof(so);
        getsockopt(s, SOL_SOCKET, SO_ERROR, &so, &sl);
        if (so != 0) {
            ::close(s);
            return fail("connection refused");
        }
    }
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return s;
}

int accept(int server, std::string* peer) {
    sockaddr_in a = {};
    socklen_t len = sizeof(a);
    const int c = ::accept(server, reinterpret_cast<sockaddr*>(&a), &len);
    if (c < 0)
        return -1;
    nonBlocking(c);
    int one = 1;
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    if (peer)
        *peer = inet_ntoa(a.sin_addr);
    return c;
}

int recv(int sock, void* buf, size_t len) {
    const int n = ::recv(sock, buf, len, 0);
    if (n > 0)
        return n;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        return 0;
    return -1;
}

bool send(int sock, const void* data, size_t len, uint32_t timeoutMs) {
    const char* p = static_cast<const char*>(data);
    const uint32_t start = os::millis();
    while (len > 0) {
        const int n = ::send(sock, p, len, 0);
        if (n > 0) {
            p += n;
            len -= n;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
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
        ::close(sock);
}
uint16_t localPort(int sock) {
    sockaddr_in a = {};
    socklen_t len = sizeof(a);
    if (getsockname(sock, reinterpret_cast<sockaddr*>(&a), &len) != 0)
        return 0;
    return ntohs(a.sin_port);
}

std::string localIp(int sock) {
    sockaddr_in a = {};
    socklen_t len = sizeof(a);
    if (getsockname(sock, reinterpret_cast<sockaddr*>(&a), &len) != 0)
        return "";
    return inet_ntoa(a.sin_addr);
}


} // namespace net
} // namespace nilka

#endif // NILKA_SIM
