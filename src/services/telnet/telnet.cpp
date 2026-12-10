#include "telnet.h"

#include <nilka.h>

#include <deque>

#include "system/shell/shell.h"

namespace telnet {

namespace {

namespace net = nilka::net;
namespace prefs = nilka::prefs;
using nilka::os::log;

const char* NS = "telnet";
constexpr uint32_t POLL_MS = 20;
constexpr uint32_t IDLE_TIMEOUT_MS = 15 * 60 * 1000;
constexpr int MAX_LOGIN_TRIES = 3;
constexpr size_t MAX_LINE = 256;
constexpr size_t HISTORY = 16;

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
std::string password;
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

// Сесія: розбір telnet-команд, редагування рядка з історією, логін, shell
class Session {
public:
    Session(int sock, const std::string& peer) : sock(sock), out(sock), sh(out), peer(peer) {
        // Сервер сам відлунює символи, клієнт — посимвольний режим
        const uint8_t neg[] = {IAC, WILL, OPT_ECHO, IAC, WILL, OPT_SGA, IAC, DO, OPT_SGA};
        out.raw(neg, sizeof(neg));
        sh.banner();
        // ^C під час довгої команди / Lua: підглядаємо в сокет (решту введеного під час виконання відкидаємо)
        sh.interrupted = [this] {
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
        Guard g;
        login = !password.empty();
        lastInput = nilka::os::millis();
        promptNow();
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
        for (int i = 0; i < n && alive; i++)
            feed(buf[i]);
        return alive && !out.broken;
    }

private:
    enum class Tn { Data, Iac, Opt, Sb, SbIac };
    enum class Esc { None, Esc, Csi };

    void promptNow() {
        out.print(login ? "Password: " : sh.prompt().c_str());
    }

    void feed(uint8_t c) {
        switch (tn) {
            case Tn::Iac:
                if (c == IAC) {
                    tn = Tn::Data;
                    return; // екранований 0xFF — не символ рядка
                }
                tn = (c == SB) ? Tn::Sb : (c >= WILL && c <= DONT) ? Tn::Opt : Tn::Data;
                return;
            case Tn::Opt:
                tn = Tn::Data;
                return;
            case Tn::Sb:
                if (c == IAC)
                    tn = Tn::SbIac;
                return;
            case Tn::SbIac:
                tn = (c == SE) ? Tn::Data : Tn::Sb;
                return;
            case Tn::Data:
                if (c == IAC) {
                    tn = Tn::Iac;
                    return;
                }
                break;
        }
        key(c);
    }

    void key(uint8_t c) {
        // Стрілки: ESC [ A / B (історія), решту ESC-послідовностей ковтаємо
        if (esc == Esc::Esc) {
            esc = c == '[' ? Esc::Csi : Esc::None;
            return;
        }
        if (esc == Esc::Csi) {
            if (c >= 0x40 && c <= 0x7e) {
                esc = Esc::None;
                if (!login && (c == 'A' || c == 'B'))
                    historyStep(c == 'A' ? -1 : 1);
            }
            return;
        }
        if (c == 0x1b) {
            esc = Esc::Esc;
            return;
        }

        const bool afterCr = lastCr;
        lastCr = c == '\r';
        if (c == '\r' || (c == '\n' && !afterCr)) {
            submit();
            return;
        }
        if (c == '\n' || c == 0)
            return; // \r\n або \r\0
        if (c == 0x7f || c == 0x08) {
            if (!line.empty()) {
                line.pop_back();
                if (!login)
                    out.print("\b \b");
            }
            return;
        }
        if (c == 0x03) { // Ctrl-C
            line.clear();
            out.print("^C\n");
            promptNow();
            return;
        }
        if (c == 0x04 && line.empty() && sh.mode) { // Ctrl-D у REPL — вийти з нього
            sh.mode = nullptr;
            out.print("\n");
            promptNow();
            return;
        }
        if (c == 0x04 && line.empty()) { // Ctrl-D
            out.print("\n");
            alive = false;
            return;
        }
        if (c < 0x20 || line.size() >= MAX_LINE)
            return;
        line += char(c);
        if (!login)
            out.write(reinterpret_cast<const char*>(&c), 1);
    }

    void submit() {
        out.print("\n");
        const std::string l = line;
        line.clear();
        histPos = -1;
        if (login) {
            std::string pass;
            {
                Guard g;
                pass = password;
            }
            if (l == pass) {
                login = false;
                log("[telnet] %s logged in\n", peer.c_str());
            } else if (++tries >= MAX_LOGIN_TRIES) {
                out.print("Login incorrect\n");
                log("[telnet] %s: wrong password\n", peer.c_str());
                alive = false;
                return;
            } else {
                nilka::os::sleepMs(1000);
                out.print("Login incorrect\n");
            }
            promptNow();
            return;
        }
        if (!l.empty() && (history.empty() || history.back() != l)) {
            history.push_back(l);
            if (history.size() > HISTORY)
                history.pop_front();
        }
        interruptSeen = false;
        if (!sh.exec(l)) {
            alive = false;
            return;
        }
        promptNow();
    }

    void historyStep(int dir) {
        if (history.empty())
            return;
        int p = histPos < 0 ? int(history.size()) : histPos;
        p += dir;
        if (p < 0)
            p = 0;
        std::string next;
        if (p >= int(history.size())) {
            histPos = -1;
        } else {
            histPos = p;
            next = history[p];
        }
        // Стерти поточний рядок на екрані і показати новий
        for (size_t i = 0; i < line.size(); i++)
            out.print("\b \b");
        line = next;
        out.print(line);
    }

    int sock;
    SocketOutput out;
    shell::Shell sh;
    std::string peer;
    std::string line;
    std::deque<std::string> history;
    int histPos = -1;
    Tn tn = Tn::Data;
    Esc esc = Esc::None;
    bool lastCr = false;
    bool login = false;
    bool alive = true;
    int tries = 0;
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
    nilka::os::startTask("telnet", task, nullptr, 24 * 1024, 1, -1);
}

} // namespace

void begin() {
    Guard g;
    if (started)
        return;
    started = true;
    on = prefs::getInt(NS, "enabled", 0) != 0;
    password = prefs::getString(NS, "pass", "");
    if (on)
        startTask();
}

void setEnabled(bool v) {
    Guard g;
    on = v;
    prefs::putInt(NS, "enabled", v ? 1 : 0);
    if (on && started)
        startTask();
}

bool enabled() {
    Guard g;
    return on;
}

void setPassword(const std::string& pass) {
    Guard g;
    password = pass;
    prefs::putString(NS, "pass", pass);
}

bool hasPassword() {
    Guard g;
    return !password.empty();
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
