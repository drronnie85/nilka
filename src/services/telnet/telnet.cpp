#include "telnet.h"

#include <nilka.h>

#include "services/network/network.h"

#include "system/shell/terminal.h"

#include <algorithm>
#include <vector>

namespace telnet {

namespace {

namespace net = nilka::net;
namespace prefs = nilka::prefs;
using nilka::os::log;

const char* NS = "telnet";
constexpr uint32_t POLL_MS = 20;
constexpr uint32_t IDLE_TIMEOUT_MS = 15 * 60 * 1000;

// Telnet-протокол
constexpr uint8_t IAC = 255, DONT = 254, DO = 253, WONT = 252, WILL = 251, SB = 250, SE = 240;
constexpr uint8_t OPT_ECHO = 1, OPT_SGA = 3, OPT_NAWS = 31; // NAWS — розмір вікна (RFC 1073)

nilka::os::RecursiveMutex& mtx() {
    static nilka::os::RecursiveMutex m;
    return m;
}

struct Guard {
    Guard() {
        mtx().lock();
    }
    ~Guard() {
        mtx().unlock();
    }
};

constexpr int MAX_SESSIONS = 3;

bool on = false;
std::vector<std::string> peers; // під mtx: адреси відкритих сеансів
bool started = false;
bool running = false; // слухач живий (вимкнений telnet — без таска)

// Вивід у сокет: \n -> \r\n, 0xFF подвоюється (IAC)
class SocketOutput : public shell::Output {
public:
    explicit SocketOutput(int s) : sock(s) {
    }
    void write(const char* s, size_t n) override {
        std::string buf;
        buf.reserve(n + 8);
        for (size_t i = 0; i < n; i++) {
            if (s[i] == '\n')
                buf += "\r\n";
            else if (uint8_t(s[i]) == IAC)
                buf += "\xff\xff";
            else
                buf += s[i];
        }
        if (!net::send(sock, buf.data(), buf.size()))
            broken = true;
    }
    void raw(const void* d, size_t n) {
        if (!net::send(sock, d, n))
            broken = true;
    }
    bool broken = false;

private:
    int sock;
};

// Сесія: розбір telnet-команд (IAC), решта — у термінал (редагування рядка, історія, логін, shell)
class Session {
public:
    Session(int sock, const std::string& peer)
        : sock(sock), out(sock), term(out, "", "telnet " + peer) {
        // Сервер сам відлунює символи, клієнт — посимвольний режим і повідомляє розмір вікна (при кожній зміні)
        const uint8_t neg[] = {IAC, WILL, OPT_ECHO, IAC, WILL, OPT_SGA, IAC, DO, OPT_SGA, IAC, DO, OPT_NAWS};
        out.raw(neg, sizeof(neg));
        lastInput = nilka::os::millis();
        term.start();
    }

    // false — сесію завершено
    bool poll() {
        term.poll(); // кінець команди, фонові задачі, wall
        uint8_t buf[64];
        const int n = net::recv(sock, buf, sizeof(buf));
        if (n < 0)
            return false;
        if (n == 0) {
            if (term.busy()) // довга команда без вводу (top) — не бездіяльність
                lastInput = nilka::os::millis();
            return term.alive() && !out.broken && nilka::os::millis() - lastInput < IDLE_TIMEOUT_MS;
        }
        lastInput = nilka::os::millis();
        for (int i = 0; i < n && term.alive(); i++) {
            if (feed(buf[i]))
                term.key(buf[i]);
        }
        return term.alive() && !out.broken;
    }

private:
    enum class Tn { Data, Iac, Opt, Sb, SbIac };

    // true — байт даних для термінала
    bool feed(uint8_t c) {
        switch (tn) {
            case Tn::Iac:
                tn = (c == SB) ? Tn::Sb : (c >= WILL && c <= DONT) ? Tn::Opt : Tn::Data;
                sbLen = 0;
                return false; // у т.ч. екранований 0xFF — не символ рядка
            case Tn::Opt:
                tn = Tn::Data;
                return false;
            case Tn::Sb:
                if (c == IAC)
                    tn = Tn::SbIac;
                else if (sbLen < sizeof(sb))
                    sb[sbLen++] = c;
                return false;
            case Tn::SbIac:
                if (c == SE) {
                    tn = Tn::Data;
                    if (sbLen >= 5 && sb[0] == OPT_NAWS) // IAC SB NAWS w16 h16 IAC SE
                        term.resize(sb[1] << 8 | sb[2], sb[3] << 8 | sb[4]);
                } else {
                    tn = Tn::Sb;
                    if (c == IAC && sbLen < sizeof(sb)) // IAC IAC — байт 255 даних
                        sb[sbLen++] = c;
                }
                return false;
            case Tn::Data:
                if (c == IAC) {
                    tn = Tn::Iac;
                    return false;
                }
                return true;
        }
        return false;
    }

    int sock;
    SocketOutput out;
    shell::Terminal term;
    Tn tn = Tn::Data;
    uint8_t sb[8]; // підпереговори (SB ... SE)
    size_t sbLen = 0;
    uint32_t lastInput = 0;
};

bool wantListen() {
    Guard g;
#ifdef NILKA_SIM
    return on;
#else
    return on && nilka::wifi::state() == nilka::wifi::State::Connected;
#endif
}

struct SessionStart {
    int sock;
    std::string peer;
};

// Сеанс — свій таск: команди теж окремими тасками (Terminal), тут лише ввід/вивід
void sessionTask(void* p) {
    auto* st = static_cast<SessionStart*>(p);
    const int sock = st->sock;
    const std::string peer = st->peer;
    delete st;
    log("[telnet] %s connected\n", peer.c_str());
    {
        nilka::os::survive("telnet", [&] {
            Session session(sock, peer);
            while (wantListen() && session.poll())
                nilka::os::sleepMs(POLL_MS);
        });
    }
    net::close(sock);
    log("[telnet] %s disconnected\n", peer.c_str());
    Guard g;
    auto it = std::find(peers.begin(), peers.end(), peer);
    if (it != peers.end())
        peers.erase(it);
}

void task(void*) {
    int server = -1;
    for (;;) {
        if (server < 0) {
            Guard g;
            if (!on) {
                running = false; // вимкнено — таск не тримає стек
                return;
            }
        }
        const bool want = wantListen();
        if (!want && server >= 0) {
            net::close(server); // сеанси закриються самі (wantListen)
            server = -1;
            log("[telnet] stopped\n");
        } else if (want && server < 0) {
            server = net::listenTcp(PORT);
            if (server >= 0)
                log("[telnet] listening on port %d\n", PORT);
            else
                nilka::os::sleepMs(2000); // порт зайнятий тощо — спробуємо пізніше
        }

        if (server >= 0) {
            std::string peer;
            const int c = net::accept(server, &peer);
            if (c >= 0) {
                bool full;
                {
                    Guard g;
                    full = peers.size() >= size_t(MAX_SESSIONS);
                    if (!full)
                        peers.push_back(peer);
                }
                if (full) {
                    const char busy[] = "nilka: too many sessions\r\n";
                    net::send(c, busy, sizeof(busy) - 1);
                    net::close(c);
                } else {
                    // Стек: редагування рядка, доповнення, /etc/profile (може запустити Lua)
                    auto* start = new SessionStart{c, peer};
                    if (!nilka::os::startTask("telnet", sessionTask, start, NILKA_STACK(24 * 1024, 10 * 1024), 1, -1, true)) {
                        delete start; // стек не виділився: місце сеансу — назад
                        net::close(c);
                        Guard g;
                        peers.erase(std::find(peers.begin(), peers.end(), peer));
                    }
                }
            }
        }
        nilka::os::sleepMs(POLL_MS);
    }
}

void startTask() {
    // під Guard
    if (running)
        return;
    running = true;
    nilka::os::startTask("telnetd", task, nullptr, 4096, 1, -1, true); // стек у PSRAM
}

} // namespace

void begin() {
    Guard g;
    if (started)
        return;
    started = true;
    on = prefs::getInt(NS, "enabled", 0) != 0; // без шифрування — вмикають свідомо; типово — SSH
    if (on)
        startTask();
}

void setEnabled(bool v) {
    {
        Guard g;
        on = v;
        prefs::putInt(NS, "enabled", v ? 1 : 0);
        if (on && started)
            startTask();
    }
    network::announce(); // mDNS: сервіс з'явився / зник
}

bool enabled() {
    Guard g;
    return on;
}

std::string status() {
    Guard g;
    if (!on)
        return "Off";
    if (peers.size() == 1)
        return "Client " + peers[0];
    if (!peers.empty())
        return "Clients: " + std::to_string(peers.size());
#ifdef NILKA_SIM
    return "telnet 127.0.0.1";
#else
    if (nilka::wifi::state() != nilka::wifi::State::Connected)
        return "Waiting for WiFi";
    return "telnet " + nilka::wifi::ip();
#endif
}

} // namespace telnet
