#ifdef NILKA_SIM
// Сокети симулятора (winsock). Слухаємо лише 127.0.0.1 — без запиту брандмауера Windows.
#include <winsock2.h>
#include <ws2tcpip.h>
// після winsock
#include <iphlpapi.h>
#include <icmpapi.h>

#include <stdio.h>
#include <stdlib.h>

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

// Кілька симуляторів водночас (автотести): NILKA_SIM_PORTS зсуває порти серверів; 0 — вільний порт, як і був
uint16_t shifted(uint16_t port) {
    static const int off = getenv("NILKA_SIM_PORTS") ? atoi(getenv("NILKA_SIM_PORTS")) : 0;
    return port ? uint16_t(port + off) : 0;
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
    a.sin_port = htons(shifted(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == SOCKET_ERROR || listen(s, backlog) == SOCKET_ERROR) {
        closesocket(s);
        return -1;
    }
    nonBlocking(s);
    return int(s);
}

namespace {
bool ownIp(uint32_t netOrder) { // симулятор слухає лише 127.0.0.1
    const uint32_t a = ntohl(netOrder);
    return (a >> 24) == 127 || (a >> 24) == 0;
}
} // namespace

bool ownAddress(const std::string& host) {
    if (!os::appTag())
        return false;
    const std::string ip = resolve(host);
    in_addr a;
    return !ip.empty() && inet_pton(AF_INET, ip.c_str(), &a) == 1 && ownIp(a.s_addr);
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
    if (os::appTag() && ownIp(reinterpret_cast<const sockaddr_in*>(res->ai_addr)->sin_addr.s_addr)) {
        freeaddrinfo(res);
        return fail("permission denied: own address");
    }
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


int listenUdp(uint16_t port) {
    init();
    const auto s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET)
        return -1;
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(shifted(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        closesocket(s);
        return -1;
    }
    nonBlocking(s);
    return int(s);
}

int recvFrom(int sock, void* buf, size_t len, UdpPeer& from) {
    sockaddr_in a = {};
    int sl = sizeof(a);
    const int n = int(::recvfrom(SOCKET(sock), static_cast<char*>(buf), int(len), 0, reinterpret_cast<sockaddr*>(&a), &sl));
    from.ip = a.sin_addr.s_addr;
    from.port = a.sin_port;
    return n > 0 ? n : 0;
}

bool sendTo(int sock, const void* data, size_t len, const UdpPeer& to) {
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = to.ip;
    a.sin_port = to.port;
    return ::sendto(SOCKET(sock), static_cast<const char*>(data), int(len), 0, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == int(len);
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

std::string trace(const std::string& ip, int ttl, uint32_t timeoutMs, int& rtt, bool& reached) {
    init();
    IN_ADDR a;
    if (inet_pton(AF_INET, ip.c_str(), &a) != 1)
        return "";
    HANDLE h = IcmpCreateFile();
    if (h == INVALID_HANDLE_VALUE)
        return "";
    char data[32] = "nilka trace";
    char reply[sizeof(ICMP_ECHO_REPLY) + sizeof(data) + 64];
    IP_OPTION_INFORMATION opt = {};
    opt.Ttl = UCHAR(ttl);
    const DWORD n = IcmpSendEcho(h, a.S_un.S_addr, data, sizeof(data), &opt, reply, sizeof(reply), timeoutMs);
    IcmpCloseHandle(h);
    const auto* r = reinterpret_cast<ICMP_ECHO_REPLY*>(reply);
    if (n == 0 || (r->Status != IP_SUCCESS && r->Status != IP_TTL_EXPIRED_TRANSIT))
        return "";
    rtt = int(r->RoundTripTime);
    reached = r->Status == IP_SUCCESS;
    char buf[INET_ADDRSTRLEN] = "";
    IN_ADDR from;
    from.S_un.S_addr = r->Address;
    inet_ntop(AF_INET, &from, buf, sizeof(buf));
    return buf;
}

std::vector<Connection> connections() {
    std::vector<Connection> out;
    ULONG size = 0;
    GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0);
    std::vector<char> buf(size + 4096);
    size = ULONG(buf.size());
    if (GetExtendedTcpTable(buf.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) != NO_ERROR)
        return out;
    static const char* const STATES[] = {"CLOSED",     "CLOSED",     "LISTEN",  "SYN_SENT", "SYN_RCVD", "ESTABLISHED", "FIN_WAIT_1",
                                         "FIN_WAIT_2", "CLOSE_WAIT", "CLOSING", "LAST_ACK", "TIME_WAIT", "CLOSED"};
    const auto* t = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(buf.data());
    for (DWORD i = 0; i < t->dwNumEntries; i++) {
        const auto& r = t->table[i];
        if (r.dwOwningPid != GetCurrentProcessId())
            continue;
        char l[INET_ADDRSTRLEN] = "", f[INET_ADDRSTRLEN] = "";
        inet_ntop(AF_INET, &r.dwLocalAddr, l, sizeof(l));
        inet_ntop(AF_INET, &r.dwRemoteAddr, f, sizeof(f));
        out.push_back({l, f, ntohs(u_short(r.dwLocalPort)), ntohs(u_short(r.dwRemotePort)), STATES[r.dwState <= 12 ? r.dwState : 0]});
    }
    return out;
}

} // namespace net
} // namespace nilka

#endif // NILKA_SIM
