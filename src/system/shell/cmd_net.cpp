// Мережа й час: wget curl ping nslookup/host nc hostname date.
#include <time.h>

#include "cmdutil.h"
#include "services/network/network.h"

#ifndef NILKA_SIM
#include <sys/time.h>
#endif

namespace shell {

namespace os = nilka::os;
namespace fs = nilka::fs;
namespace net = nilka::net;
namespace http = nilka::http;

namespace {

bool interrupted(Shell& sh) {
    return sh.interrupted && sh.interrupted();
}

// Ім'я файлу з URL: останній сегмент шляху без ?query; порожньо — index.html
std::string urlFile(const std::string& url) {
    std::string p = url;
    const size_t q = p.find_first_of("?#");
    if (q != std::string::npos)
        p.erase(q);
    const size_t scheme = p.find("://");
    const size_t slash = p.find('/', scheme == std::string::npos ? 0 : scheme + 3);
    if (slash == std::string::npos)
        return "index.html";
    std::string name = p.substr(p.rfind('/') + 1);
    return name.empty() ? "index.html" : name;
}

void cmdWget(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "O");
    if (o.rest.empty())
        return (void)usage(sh, a);
    const std::string url = o.rest[0];
    const std::string out = o.value('O');
    http::Request r;
    r.url = url.find("://") == std::string::npos ? "http://" + url : url;
    const bool toStdout = out == "-";
    if (!toStdout)
        r.file = sh.resolve(out.empty() ? urlFile(r.url) : out);
    if (!o.has('q'))
        sh.term().printf("Downloading %s ...\n", r.url.c_str());
    const http::Response res = http::execute(r);
    if (res.code < 0)
        return (void)sh.fail("wget: %s\n", res.error.c_str());
    if (res.code >= 400) {
        if (!toStdout)
            fs::remove(r.file);
        return (void)sh.fail("wget: server returned %d\n", res.code);
    }
    if (toStdout)
        sh.o().print(res.body);
    else if (!o.has('q'))
        sh.term().printf("saved %s (%s)\n", r.file.c_str(), fs::formatSize(res.size).c_str());
}

void cmdCurl(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "oXd");
    if (o.rest.empty())
        return (void)usage(sh, a);
    http::Request r;
    r.url = o.rest[0].find("://") == std::string::npos ? "http://" + o.rest[0] : o.rest[0];
    r.body = o.value('d');
    if (o.has('d') && sh.in && r.body == "@-")
        r.body = *sh.in;
    r.method = !o.value('X').empty() ? o.value('X') : o.has('d') ? "POST" : "GET";
    if (!o.value('o').empty())
        r.file = sh.resolve(o.value('o'));
    const http::Response res = http::execute(r);
    if (res.code < 0)
        return (void)sh.fail("curl: %s\n", res.error.c_str());
    if (o.has('i') || o.has('v'))
        sh.o().printf("HTTP %d, %s\n\n", res.code, fs::formatSize(res.size).c_str());
    if (r.file.empty())
        sh.o().print(res.body);
    if (o.has('f') && res.code >= 400)
        sh.status = 22;
}

void cmdPing(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "cW");
    if (o.rest.empty())
        return (void)usage(sh, a);
    const int count = o.value('c').empty() ? 4 : atoi(o.value('c').c_str());
    const uint32_t wait = o.value('W').empty() ? 1000 : uint32_t(atof(o.value('W').c_str()) * 1000);
    const std::string host = o.rest[0];
    const std::string ip = net::resolve(host);
    if (ip.empty())
        return (void)sh.fail("ping: %s: host not found\n", host.c_str());
    sh.o().printf("PING %s (%s)\n", host.c_str(), ip.c_str());
    int sent = 0, got = 0, mn = 1 << 30, mx = 0;
    long sum = 0;
    for (int i = 0; count <= 0 || i < count; i++) {
        if (interrupted(sh))
            break;
        const uint32_t t0 = os::millis();
        int ttl = 0;
        const int rtt = net::ping(ip, wait, &ttl);
        sent++;
        if (rtt >= 0) {
            got++;
            sum += rtt;
            mn = rtt < mn ? rtt : mn;
            mx = rtt > mx ? rtt : mx;
            sh.o().printf("reply from %s: seq=%d ttl=%d time=%d ms\n", ip.c_str(), i + 1, ttl, rtt);
        } else {
            sh.o().printf("timeout: seq=%d\n", i + 1);
        }
        if (count > 0 && i + 1 >= count)
            break;
        while (os::millis() - t0 < 1000 && !interrupted(sh))
            os::sleepMs(50);
    }
    sh.o().printf("--- %s: %d sent, %d received, %d%% loss", host.c_str(), sent, got,
                  sent ? (sent - got) * 100 / sent : 0);
    if (got)
        sh.o().printf(", time min/avg/max %d/%ld/%d ms", mn, sum / got, mx);
    sh.o().print("\n");
    if (!got)
        sh.status = 1;
}

void cmdNslookup(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++) {
        const std::string ip = net::resolve(a[i]);
        if (ip.empty())
            sh.fail("%s: not found\n", a[i].c_str());
        else
            sh.o().printf("%s has address %s\n", a[i].c_str(), ip.c_str());
    }
}

// nc HOST PORT / nc -l PORT: те, що набрано (рядками) — у сокет, отримане — на екран. ^C / ^D — кінець.
// З конвеєра: надіслати stdin, вивести відповідь (до закриття або -w секунд тиші).
void cmdNc(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "w");
    const uint32_t idle = o.value('w').empty() ? 2000 : uint32_t(atof(o.value('w').c_str()) * 1000);
    int sock = -1;
    if (o.has('l')) {
        if (o.rest.empty())
            return (void)usage(sh, a);
        const int srv = net::listenTcp(uint16_t(atoi(o.rest.back().c_str())));
        if (srv < 0)
            return (void)sh.fail("nc: can't listen on %s\n", o.rest.back().c_str());
        sh.term().printf("listening on port %s ...\n", o.rest.back().c_str());
        std::string peer;
        while ((sock = net::accept(srv, &peer)) < 0) {
            if (interrupted(sh)) {
                net::close(srv);
                return;
            }
            if (sh.interactive() && sh.readByte(50) == -2)
                break;
            os::sleepMs(50);
        }
        net::close(srv);
        if (sock < 0)
            return;
        sh.term().printf("connection from %s\n", peer.c_str());
    } else {
        if (o.rest.size() < 2)
            return (void)usage(sh, a);
        std::string err;
        sock = net::connectTcp(o.rest[0], uint16_t(atoi(o.rest[1].c_str())), 5000, &err);
        if (sock < 0)
            return (void)sh.fail("nc: %s:%s: %s\n", o.rest[0].c_str(), o.rest[1].c_str(), err.c_str());
    }
    char buf[512];
    if (sh.in || !sh.interactive()) {
        if (sh.in && !net::send(sock, sh.in->data(), sh.in->size()))
            sh.fail("nc: send failed\n");
        uint32_t last = os::millis();
        while (os::millis() - last < idle && !interrupted(sh)) {
            const int n = net::recv(sock, buf, sizeof(buf));
            if (n < 0)
                break;
            if (n > 0) {
                sh.o().write(buf, size_t(n));
                last = os::millis();
            } else {
                os::sleepMs(20);
            }
        }
        net::close(sock);
        return;
    }
    // Інтерактивно: відлуння рядка, Enter — надіслати
    std::string line;
    for (;;) {
        const int n = net::recv(sock, buf, sizeof(buf));
        if (n < 0) {
            sh.term().print("\n[connection closed]\n");
            break;
        }
        if (n > 0)
            sh.o().write(buf, size_t(n));
        const int c = sh.readByte(n > 0 ? 0 : 20);
        if (c == -2 || c == 4)
            break;
        if (c < 0)
            continue;
        if (c == '\r') {
            sh.term().print("\n");
            line += "\n";
            if (!net::send(sock, line.data(), line.size()))
                break;
            line.clear();
        } else if (c == 127 || c == 8) {
            if (!line.empty()) {
                size_t i = line.size() - 1;
                while (i > 0 && (uint8_t(line[i]) & 0xC0) == 0x80)
                    i--;
                line.erase(i);
                sh.term().print("\b \b");
            }
        } else if (c >= 32 || c == '\t') {
            line += char(c);
            const char ch = char(c);
            sh.term().write(&ch, 1);
        }
    }
    net::close(sock);
}

void cmdHostname(Shell& sh, const Args& a) {
    if (a.size() > 1) {
        network::setHostname(a[1]);
        return;
    }
    sh.o().print(nilka::wifi::hostname() + "\n");
}

// date [+ФОРМАТ] | date -s "РРРР-ММ-ДД ГГ:ХХ[:СС]"
void cmdDate(Shell& sh, const Args& a) {
    if (a.size() > 2 && a[1] == "-s") {
        struct tm t = {};
        int y, mo, d, h = 0, mi = 0, s = 0;
        if (sscanf(a[2].c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) < 3)
            return (void)sh.fail("date: format: \"YYYY-MM-DD HH:MM[:SS]\"\n");
        t.tm_year = y - 1900;
        t.tm_mon = mo - 1;
        t.tm_mday = d;
        t.tm_hour = h;
        t.tm_min = mi;
        t.tm_sec = s;
        t.tm_isdst = -1;
#ifdef NILKA_SIM
        return (void)sh.fail("date: the simulator uses the PC clock\n");
#else
        const timeval tv = {mktime(&t), 0};
        settimeofday(&tv, nullptr);
#endif
    }
    const time_t now = time(nullptr);
    struct tm t;
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    if (t.tm_year + 1900 < 2024)
        sh.term().print("(clock not synchronized)\n");
    const char* fmt = a.size() > 1 && a[1][0] == '+' ? a[1].c_str() + 1 : "%a %Y-%m-%d %H:%M:%S %Z";
    char buf[128];
    strftime(buf, sizeof(buf), fmt, &t);
    sh.o().printf("%s\n", buf);
}

} // namespace

extern const Command NET_COMMANDS[] = {
    {"wget", "wget [-q] [-O FILE|-] URL", cmdWget},
    {"curl", "curl [-o FILE] [-X METHOD] [-d DATA|@-] [-i] [-f] URL", cmdCurl},
    {"ping", "ping [-c COUNT] [-W SEC] HOST  (-c 0 - until ^C)", cmdPing},
    {"nslookup", "nslookup HOST...", cmdNslookup},
    {"host", "host HOST...", cmdNslookup},
    {"nc", "nc [-w SEC] HOST PORT | nc -l PORT", cmdNc},
    {"hostname", "hostname [NAME]", cmdHostname},
    {"date", "date [+FORMAT] | date -s \"YYYY-MM-DD HH:MM[:SS]\"", cmdDate},
};
extern const size_t NET_COMMANDS_COUNT = sizeof(NET_COMMANDS) / sizeof(NET_COMMANDS[0]);

} // namespace shell
