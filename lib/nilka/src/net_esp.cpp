#ifndef NILKA_SIM
#include <errno.h>
#include <esp_netif.h>
#include <esp_random.h>
#include <fcntl.h>
#include <lwip/inet.h>
#include <lwip/netdb.h>
#include <lwip/icmp.h>
#include <lwip/inet_chksum.h>
#include <lwip/ip.h>
#include <lwip/priv/tcp_priv.h>
#include <lwip/sockets.h>
#include <lwip/tcpip.h>
#include <stdio.h>
#include <string.h>

#include "net.h"
#include "os.h"
#include "ping/ping_sock.h"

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

namespace {
bool ownIp(uint32_t netOrder) {
    const uint32_t a = ntohl(netOrder);
    if ((a >> 24) == 127 || (a >> 24) == 0)
        return true;
    for (esp_netif_t* n = nullptr; (n = esp_netif_next_unsafe(n));) {
        esp_netif_ip_info_t i;
        if (esp_netif_get_ip_info(n, &i) == ESP_OK && i.ip.addr == netOrder)
            return true;
    }
    return false;
}
} // namespace

bool ownAddress(const std::string& host) {
    if (!os::appTag())
        return false;
    const std::string ip = resolve(host);
    in_addr a;
    return !ip.empty() && inet_aton(ip.c_str(), &a) && ownIp(a.s_addr);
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
    if (os::appTag() && ownIp(reinterpret_cast<const sockaddr_in*>(res->ai_addr)->sin_addr.s_addr)) {
        freeaddrinfo(res);
        return fail("permission denied: own address");
    }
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

int listenUdp(uint16_t port) {
    const auto s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0)
        return -1;
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        ::close(s);
        return -1;
    }
    nonBlocking(s);
    return int(s);
}

int recvFrom(int sock, void* buf, size_t len, UdpPeer& from) {
    sockaddr_in a = {};
    socklen_t sl = sizeof(a);
    const int n = int(::recvfrom(sock, static_cast<char*>(buf), len, 0, reinterpret_cast<sockaddr*>(&a), &sl));
    from.ip = a.sin_addr.s_addr;
    from.port = a.sin_port;
    return n > 0 ? n : 0;
}

bool sendTo(int sock, const void* data, size_t len, const UdpPeer& to) {
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = to.ip;
    a.sin_port = to.port;
    return ::sendto(sock, static_cast<const char*>(data), len, 0, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == int(len);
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

std::string resolve(const std::string& host) {
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res)
        return "";
    const std::string ip = inet_ntoa(reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr);
    freeaddrinfo(res);
    return ip;
}

namespace {
struct PingState {
    os::Signal done;
    int rtt = -1;
    int ttl = 0;
};
} // namespace

int ping(const std::string& ip, uint32_t timeoutMs, int* ttl) {
    ip_addr_t addr = {};
    if (!ipaddr_aton(ip.c_str(), &addr))
        return -1;
    esp_ping_config_t cfg = ESP_PING_DEFAULT_CONFIG();
    cfg.target_addr = addr;
    cfg.count = 1;
    cfg.timeout_ms = timeoutMs;
    cfg.interval_ms = 10;
    PingState st;
    esp_ping_callbacks_t cbs = {};
    cbs.cb_args = &st;
    cbs.on_ping_success = [](esp_ping_handle_t h, void* arg) {
        auto* s = static_cast<PingState*>(arg);
        uint32_t t = 0;
        uint8_t ttl = 0;
        esp_ping_get_profile(h, ESP_PING_PROF_TIMEGAP, &t, sizeof(t));
        esp_ping_get_profile(h, ESP_PING_PROF_TTL, &ttl, sizeof(ttl));
        s->rtt = int(t);
        s->ttl = ttl;
    };
    cbs.on_ping_end = [](esp_ping_handle_t, void* arg) {
        static_cast<PingState*>(arg)->done.give();
    };
    esp_ping_handle_t h = nullptr;
    if (esp_ping_new_session(&cfg, &cbs, &h) != ESP_OK)
        return -1;
    esp_ping_start(h);
    st.done.wait(timeoutMs + 2000);
    esp_ping_stop(h);
    esp_ping_delete_session(h);
    if (ttl)
        *ttl = st.ttl;
    return st.rtt;
}

std::string trace(const std::string& ip, int ttl, uint32_t timeoutMs, int& rtt, bool& reached) {
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    if (!inet_aton(ip.c_str(), &to.sin_addr))
        return "";
    const int s = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
    if (s < 0)
        return "";
    setsockopt(s, IPPROTO_IP, IP_TTL, &ttl, sizeof(ttl));
    static uint16_t seq = 0;
    const uint16_t id = uint16_t(esp_random()), n = ++seq;
    uint8_t pkt[sizeof(icmp_echo_hdr) + 32] = {};
    auto* h = reinterpret_cast<icmp_echo_hdr*>(pkt);
    ICMPH_TYPE_SET(h, ICMP_ECHO);
    h->id = id;
    h->seqno = htons(n);
    h->chksum = inet_chksum(pkt, sizeof(pkt));
    std::string from;
    const uint32_t start = os::millis();
    if (sendto(s, pkt, sizeof(pkt), 0, reinterpret_cast<sockaddr*>(&to), sizeof(to)) == int(sizeof(pkt))) {
        uint32_t spent;
        while (from.empty() && (spent = os::millis() - start) < timeoutMs) {
            timeval tv = {long((timeoutMs - spent) / 1000), long((timeoutMs - spent) % 1000 * 1000 + 1)};
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            uint8_t buf[128];
            sockaddr_in a = {};
            socklen_t al = sizeof(a);
            const int got = recvfrom(s, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&a), &al);
            if (got <= 0)
                continue;
            // IP-заголовок, ICMP; у «час вийшов» / «недосяжно» далі — заголовок нашого пакета і його перші 8 байт
            auto icmpAt = [&](int off) -> int {
                if (off + int(sizeof(ip_hdr)) > got)
                    return -1;
                const int at = off + IPH_HL_BYTES(reinterpret_cast<const ip_hdr*>(buf + off));
                return at + int(sizeof(icmp_echo_hdr)) <= got ? at : -1;
            };
            int at = icmpAt(0);
            if (at < 0)
                continue;
            const int type = buf[at];
            if (type == ICMP_TE || type == ICMP_DUR)
                at = icmpAt(at + 8);
            else if (type != ICMP_ER)
                continue; // наш власний запит до себе тощо
            if (at < 0)
                continue;
            icmp_echo_hdr r;
            memcpy(&r, buf + at, sizeof(r));
            if (r.id != id || r.seqno != htons(n))
                continue; // чужий ping
            rtt = int(os::millis() - start);
            reached = type != ICMP_TE;
            from = inet_ntoa(a.sin_addr);
        }
    }
    ::close(s);
    return from;
}

std::vector<Connection> connections() {
    std::vector<Connection> out;
    out.reserve(24); // без виділень під замком lwIP, поки вистачає
    auto add = [&out](const tcp_pcb* p) {
        if (out.size() >= 24)
            return;
        char l[16], r[16];
        ipaddr_ntoa_r(&p->local_ip, l, sizeof(l));
        ipaddr_ntoa_r(&p->remote_ip, r, sizeof(r));
        out.push_back({l, r, p->local_port, p->remote_port, tcp_debug_state_str(p->state)});
    };
    LOCK_TCPIP_CORE();
    for (const tcp_pcb_listen* p = tcp_listen_pcbs.listen_pcbs; p; p = p->next) {
        char l[16];
        ipaddr_ntoa_r(&p->local_ip, l, sizeof(l));
        if (out.size() < 24)
            out.push_back({l, "0.0.0.0", p->local_port, 0, "LISTEN"});
    }
    for (const tcp_pcb* p = tcp_active_pcbs; p; p = p->next)
        add(p);
    for (const tcp_pcb* p = tcp_tw_pcbs; p; p = p->next)
        add(p);
    UNLOCK_TCPIP_CORE();
    return out;
}


} // namespace net
} // namespace nilka

#endif // NILKA_SIM
