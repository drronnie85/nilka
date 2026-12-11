#include "telnet.h"

#include <nilka.h>

#include "services/network/network.h"

#include "system/shell/terminal.h"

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
constexpr uint8_t OPT_ECHO = 1, OPT_SGA = 3;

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

bool on = false;
std::string passwd;
std::string peerIp; // під mtx
bool started = false;
bool running = false; // таск живий (вимкнений telnet — без таска)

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
        : sock(sock), out(sock), term(out, [] {
              Guard g;
              return passwd;
          }, "telnet " + peer) {
        // Сервер сам відлунює символи, клієнт — посимвольний режим
        const uint8_t neg[] = {IAC, WILL, OPT_ECHO, IAC, WILL, OPT_SGA, IAC, DO, OPT_SGA};
        out.raw(neg, sizeof(neg));
        // ^C під час довгої команди / Lua: підглядаємо в сокет (решту введеного під час виконання відкидаємо)
        term.shell().interrupted = [this] {
            const uint32_t now = nilka::os::millis();
            if (now - lastPeek < 50)
                return interruptSeen;
            lastPeek = now;
            uint8_t b[32];
            const int n = net::recv(this->sock, b, sizeof(b));
            if (n < 0)
                interruptSeen = true; // клієнт відключився
            for (int i = 0; i < n; i++)
                if (b[i] == 0x03)
                    interruptSeen = true;
            return interruptSeen;
        };
        lastInput = nilka::os::millis();
        term.start();
    }

    // false — сесію завершено
    bool poll() {
        uint8_t buf[64];
        const int n = net::recv(sock, buf, sizeof(buf));
        if (n < 0)
            return false;
        if (n == 0)
            return !out.broken && nilka::os::millis() - lastInput < IDLE_TIMEOUT_MS;
        lastInput = nilka::os::millis();
        for (int i = 0; i < n && term.alive(); i++) {
            if (feed(buf[i])) {
                interruptSeen = false;
                term.key(buf[i]);
            }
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
                return false; // у т.ч. екранований 0xFF — не символ рядка
            case Tn::Opt:
                tn = Tn::Data;
                return false;
            case Tn::Sb:
                if (c == IAC)
                    tn = Tn::SbIac;
                return false;
            case Tn::SbIac:
                tn = (c == SE) ? Tn::Data : Tn::Sb;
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
    uint32_t lastInput = 0;
    uint32_t lastPeek = 0;
    bool interruptSeen = false;
};

bool wantListen() {
    Guard g;
#ifdef NILKA_SIM
    return on;
#else
    return on && nilka::wifi::state() == nilka::wifi::State::Connected;
#endif
}

void task(void*) {
    int server = -1;
    int client = -1;
    Session* session = nullptr;
    auto dropClient = [&] {
        delete session;
        session = nullptr;
        net::close(client);
        client = -1;
        Guard g;
        if (!peerIp.empty())
            log("[telnet] %s disconnected\n", peerIp.c_str());
        peerIp.clear();
    };

    for (;;) {
        if (server < 0) {
            Guard g;
            if (!on) {
                running = false; // вимкнено — таск не тримає 24 КБ стека
                return;
            }
        }
        const bool want = wantListen();
        if (!want && server >= 0) {
            if (client >= 0)
                dropClient();
            net::close(server);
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
                if (client >= 0) {
                    const char busy[] = "nilka: another session is active\r\n";
                    net::send(c, busy, sizeof(busy) - 1);
                    net::close(c);
                } else {
                    client = c;
                    {
                        Guard g;
                        peerIp = peer;
                    }
                    log("[telnet] %s connected\n", peer.c_str());
                    session = new Session(client, peer);
                }
            }
        }

        if (session && !session->poll())
            dropClient();

        nilka::os::sleepMs(POLL_MS);
    }
}

void startTask() {
    // під Guard
    if (running)
        return;
    running = true;
    // Стек: shell + сесія + fs/форматування + Lua (парсер рекурсивний)
    nilka::os::startTask("telnet", task, nullptr, 24 * 1024, 1, -1, true); // стек у PSRAM
}

} // namespace

void begin() {
    Guard g;
    if (started)
        return;
    started = true;
    on = prefs::getInt(NS, "enabled", 0) != 0;
    passwd = prefs::getString(NS, "pass", "");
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

void setPassword(const std::string& pass) {
    Guard g;
    passwd = pass;
    prefs::putString(NS, "pass", pass);
}

bool hasPassword() {
    Guard g;
    return !passwd.empty();
}

std::string password() {
    Guard g;
    return passwd;
}

std::string status() {
    Guard g;
    if (!on)
        return "Off";
    if (!peerIp.empty())
        return "Client " + peerIp;
#ifdef NILKA_SIM
    return "telnet 127.0.0.1";
#else
    if (nilka::wifi::state() != nilka::wifi::State::Connected)
        return "Waiting for WiFi";
    return "telnet " + nilka::wifi::ip();
#endif
}

} // namespace telnet
