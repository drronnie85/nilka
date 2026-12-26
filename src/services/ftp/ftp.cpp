#include "ftp.h"

#include <nilka.h>

#include "services/network/network.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "system/shell/shell.h"
#include "system/users.h"
#include "system/version.h"

namespace ftp {

namespace {

namespace fs = nilka::fs;
namespace net = nilka::net;
namespace prefs = nilka::prefs;
using nilka::os::log;
using nilka::os::millis;

const char* NS = "ftp";
constexpr uint32_t POLL_MS = 20;
constexpr uint32_t IDLE_TIMEOUT_MS = 15 * 60 * 1000;
constexpr uint32_t DATA_ACCEPT_MS = 10000; // клієнт підключається до пасивного порту
constexpr uint32_t DATA_IDLE_MS = 30000; // передача стоїть
constexpr size_t MAX_LINE = 512;
constexpr size_t CHUNK = 8192;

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
std::string peerIp; // під mtx
bool started = false;
bool running = false; // таск живий (вимкнений ftp — без таска)

std::string upper(std::string s) {
    for (char& c : s)
        c = char(toupper(uint8_t(c)));
    return s;
}

bool under(const std::string& p, const char* root) {
    const size_t n = strlen(root);
    return p.compare(0, n, root) == 0 && (p.size() == n || p[n] == '/');
}

// Шлях на змонтованому томі (не сам віртуальний корінь)
bool onVolume(const std::string& p) {
    const char* v = fs::volumeOf(p); // через bind (/home, /etc...) — том джерела
    return v && fs::mounted(v);
}

bool isVolumeRoot(const std::string& p) {
    for (const std::string& r : fs::roots())
        if (p == r)
            return true;
    return false;
}

bool isDir(const std::string& p) {
    if (p == "/")
        return true;
    if (!onVolume(p))
        return false;
    fs::Entry e;
    return fs::stat(p, e) && e.dir;
}

class Session {
public:
    Session(int sock, std::string peer) : ctrl(sock), peer(std::move(peer)) {
        lastActivity = millis();
        reply(220, NILKA_OS_NAME " FTP on " NILKA_BOARD_TITLE);
    }

    ~Session() {
        nilka::os::setUid(users::ROOT_UID); // таск сервера — знову root
        net::close(pasv);
        if (buf)
            nilka::os::reallocLarge(buf, 0);
    }

    // false — сесію завершено
    bool poll() {
        char tmp[128];
        for (;;) {
            const int n = net::recv(ctrl, tmp, sizeof(tmp));
            if (n < 0)
                return false;
            if (n == 0)
                break;
            lastActivity = millis();
            for (int i = 0; i < n; i++) {
                const char c = tmp[i];
                if (c == '\n') {
                    if (!line.empty() && line.back() == '\r')
                        line.pop_back();
                    std::string l;
                    l.swap(line);
                    if (!command(l))
                        return false;
                } else if (line.size() < MAX_LINE) {
                    line += c;
                }
            }
        }
        if (millis() - lastActivity > IDLE_TIMEOUT_MS) {
            reply(421, "Idle timeout");
            return false;
        }
        return true;
    }

private:
    void reply(int code, const std::string& text) {
        char head[8];
        snprintf(head, sizeof(head), "%d ", code);
        const std::string s = head + text + "\r\n";
        net::send(ctrl, s.data(), s.size());
    }

    void raw(const std::string& s) {
        net::send(ctrl, s.data(), s.size());
    }

    std::string resolve(const std::string& arg) const {
        return shell::resolvePath(cwd, arg.empty() ? "." : arg);
    }

    // Аргумент LIST/NLST/MLSD: без опцій ("-la")
    static std::string listArg(const std::string& arg) {
        size_t i = 0;
        while (i < arg.size() && arg[i] == '-') {
            const size_t sp = arg.find(' ', i);
            if (sp == std::string::npos)
                return "";
            i = sp + 1;
            while (i < arg.size() && arg[i] == ' ')
                i++;
        }
        return arg.substr(i);
    }

    // ---- канал даних (лише пасивний)

    bool openPassive(bool extended) {
        net::close(pasv);
        pasv = net::listenTcp(0);
        const uint16_t port = pasv >= 0 ? net::localPort(pasv) : 0;
        if (!port) {
            net::close(pasv);
            pasv = -1;
            reply(425, "Can't open data port");
            return false;
        }
        char text[80];
        if (extended) {
            snprintf(text, sizeof(text), "Entering Extended Passive Mode (|||%u|)", unsigned(port));
            reply(229, text);
        } else {
            std::string ip = net::localIp(ctrl);
            for (char& c : ip)
                if (c == '.')
                    c = ',';
            snprintf(text, sizeof(text), "Entering Passive Mode (%s,%u,%u)", ip.c_str(), unsigned(port >> 8), unsigned(port & 0xFF));
            reply(227, text);
        }
        return true;
    }

    // Приймає з'єднання даних (після відповіді 150); -1 — не дочекались
    int acceptData() {
        if (pasv < 0)
            return -1;
        const uint32_t start = millis();
        int d = -1;
        while (millis() - start < DATA_ACCEPT_MS) {
            std::string from;
            d = net::accept(pasv, &from);
            if (d >= 0 && from == peer)
                break;
            if (d >= 0) { // чуже з'єднання на порт даних (крадіжка файлу / підміна завантаження) — відкинути
                log("[ftp] data connection from %s rejected (control: %s)\n", from.c_str(), peer.c_str());
                net::close(d);
            }
            d = -1;
            nilka::os::sleepMs(5);
        }
        net::close(pasv); // один PASV — одна передача
        pasv = -1;
        return d;
    }

    char* buffer() {
        if (!buf)
            buf = static_cast<char*>(nilka::os::reallocLarge(nullptr, CHUNK));
        return buf;
    }

    // Текст (список) — у канал даних
    void sendListing(const std::string& text) {
        if (pasv < 0) {
            reply(425, "Use PASV first");
            return;
        }
        reply(150, "Here comes the listing");
        const int d = acceptData();
        if (d < 0) {
            reply(425, "Data connection failed");
            return;
        }
        const bool ok = text.empty() || net::send(d, text.data(), text.size(), DATA_IDLE_MS);
        net::close(d);
        reply(ok ? 226 : 426, ok ? "Transfer complete" : "Transfer aborted");
    }

    // ---- списки

    // false — немає такої папки
    bool entries(const std::string& dir, std::vector<fs::Entry>& out) {
        out.clear();
        if (dir == "/") {
            for (const std::string& r : fs::roots()) {
                fs::Entry e;
                if (fs::mounted(r.c_str()) && fs::stat(r, e))
                    out.push_back({r.substr(1), e.dir, e.size});
            }
            return true;
        }
        return onVolume(dir) && fs::list(dir, out);
    }

    void cmdList(const std::string& arg, char kind) {
        const std::string p = resolve(listArg(arg));
        std::vector<fs::Entry> v;
        fs::Entry single;
        if (isDir(p)) {
            if (!entries(p, v)) {
                reply(550, "Can't list");
                return;
            }
        } else if (onVolume(p) && fs::stat(p, single)) {
            single.name = fs::basename(p);
            v.push_back(single);
        } else {
            reply(550, "No such file or directory");
            return;
        }
        std::string text;
        char row[96];
        for (const fs::Entry& e : v) {
            if (kind == 'N') {
                text += e.name + "\r\n";
            } else if (kind == 'M') {
                snprintf(row, sizeof(row), "type=%s;size=%llu; ", e.dir ? "dir" : "file", (unsigned long long)e.size);
                text += row + e.name + "\r\n";
            } else {
                // Дати змін ФС не дає — фіксована
                snprintf(row, sizeof(row), "%s 1 nilka nilka %12llu Jan  1  2025 ", e.dir ? "drwxr-xr-x" : "-rw-r--r--",
                         (unsigned long long)(e.dir ? 0 : e.size));
                text += row + e.name + "\r\n";
            }
        }
        sendListing(text);
    }

    // ---- файли

    void cmdRetr(const std::string& arg) {
        const std::string p = resolve(arg);
        fs::Entry e;
        if (!onVolume(p) || !fs::stat(p, e) || e.dir) {
            reply(550, "No such file");
            return;
        }
        FILE* f = fs::open(p, "rb");
        if (!f || (rest && fseek(f, long(rest), SEEK_SET) != 0)) {
            if (f)
                fclose(f);
            rest = 0;
            reply(550, "Can't open file");
            return;
        }
        rest = 0;
        if (pasv < 0) {
            fclose(f);
            reply(425, "Use PASV first");
            return;
        }
        reply(150, "Opening data connection");
        const int d = acceptData();
        char* b = buffer();
        bool ok = d >= 0 && b;
        while (ok) {
            const size_t n = fread(b, 1, CHUNK, f);
            if (n == 0)
                break;
            ok = net::send(d, b, n, DATA_IDLE_MS);
        }
        fclose(f);
        net::close(d);
        reply(ok ? 226 : 426, ok ? "Transfer complete" : "Transfer aborted");
    }

    void cmdStor(const std::string& arg, bool append) {
        const std::string p = resolve(arg);
        if (!onVolume(p) || isVolumeRoot(p) || isDir(p)) {
            reply(553, "Bad file name");
            return;
        }
        FILE* f = nullptr;
        if (append) {
            f = fs::open(p, "ab");
        } else if (rest) {
            f = fs::open(p, "r+b"); // докачка: з позиції REST
            if (f && fseek(f, long(rest), SEEK_SET) != 0) {
                fclose(f);
                f = nullptr;
            }
        } else {
            f = fs::open(p, "wb");
        }
        rest = 0;
        if (!f) {
            reply(553, "Can't create file");
            return;
        }
        if (pasv < 0) {
            fclose(f);
            reply(425, "Use PASV first");
            return;
        }
        reply(150, "Ready to receive");
        const int d = acceptData();
        char* b = buffer();
        bool ok = d >= 0 && b;
        uint32_t last = millis();
        while (ok) {
            const int n = net::recv(d, b, CHUNK);
            if (n < 0)
                break; // клієнт закрив — файл повністю
            if (n == 0) {
                if (millis() - last > DATA_IDLE_MS)
                    ok = false;
                else
                    nilka::os::sleepMs(2);
                continue;
            }
            last = millis();
            ok = fwrite(b, 1, size_t(n), f) == size_t(n);
        }
        if (fclose(f) != 0)
            ok = false;
        net::close(d);
        lastActivity = millis();
        reply(ok ? 226 : 451, ok ? "Transfer complete" : "Transfer failed");
    }

    // ---- команди

    // false — завершити сесію
    bool command(const std::string& l) {
        const size_t sp = l.find(' ');
        const std::string cmd = upper(l.substr(0, sp));
        const std::string arg = sp == std::string::npos ? "" : l.substr(sp + 1);

        if (cmd == "QUIT") {
            reply(221, "Bye");
            return false;
        }
        if (cmd == "USER") {
            loggedIn = false;
            nilka::os::setUid(users::ROOT_UID);
            user = arg;
            reply(331, "Password required");
            return true;
        }
        if (cmd == "PASS") {
            users::User u;
            if (!user.empty() && users::checkRemote(user, arg, peer) && users::find(user, u)) {
                loggedIn = true;
                nilka::os::setUid(u.uid); // файли — з правами користувача
                log("[ftp] %s logged in as %s\n", peer.c_str(), user.c_str());
                reply(230, "Logged in");
                return true;
            }
            nilka::os::sleepMs(1000);
            log("[ftp] %s login failed: %s\n", peer.c_str(), user.c_str());
            reply(530, "Login incorrect");
            return ++failures < 3;
        }
        if (cmd == "SYST") {
            reply(215, "UNIX Type: L8");
            return true;
        }
        if (cmd == "FEAT") {
            raw("211-Features:\r\n UTF8\r\n SIZE\r\n MLSD\r\n EPSV\r\n PASV\r\n REST STREAM\r\n211 End\r\n");
            return true;
        }
        if (cmd == "OPTS") {
            reply(200, "OK"); // UTF8 ON — і так UTF-8
            return true;
        }
        if (cmd == "NOOP") {
            reply(200, "OK");
            return true;
        }
        if (!loggedIn) {
            reply(530, "Please login with USER and PASS");
            return true;
        }

        if (cmd == "PWD" || cmd == "XPWD") {
            reply(257, "\"" + cwd + "\" is the current directory");
        } else if (cmd == "CWD" || cmd == "XCWD") {
            const std::string p = resolve(arg);
            if (isDir(p)) {
                cwd = p;
                reply(250, "OK");
            } else {
                reply(550, "No such directory");
            }
        } else if (cmd == "CDUP" || cmd == "XCUP") {
            cwd = resolve("..");
            reply(250, "OK");
        } else if (cmd == "TYPE" || cmd == "MODE" || cmd == "STRU") {
            reply(200, "OK"); // завжди двійковий потік
        } else if (cmd == "PASV") {
            openPassive(false);
        } else if (cmd == "EPSV") {
            openPassive(true);
        } else if (cmd == "PORT" || cmd == "EPRT") {
            reply(502, "Active mode not supported, use passive");
        } else if (cmd == "LIST") {
            cmdList(arg, 'L');
        } else if (cmd == "NLST") {
            cmdList(arg, 'N');
        } else if (cmd == "MLSD") {
            cmdList(arg, 'M');
        } else if (cmd == "REST") {
            rest = strtoull(arg.c_str(), nullptr, 10);
            reply(350, "Restarting at " + std::to_string(rest));
        } else if (cmd == "RETR") {
            cmdRetr(arg);
        } else if (cmd == "STOR") {
            cmdStor(arg, false);
        } else if (cmd == "APPE") {
            cmdStor(arg, true);
        } else if (cmd == "SIZE") {
            const std::string p = resolve(arg);
            fs::Entry e;
            if (onVolume(p) && fs::stat(p, e) && !e.dir)
                reply(213, std::to_string(e.size));
            else
                reply(550, "No such file");
        } else if (cmd == "DELE") {
            const std::string p = resolve(arg);
            fs::Entry e;
            if (onVolume(p) && fs::stat(p, e) && !e.dir && fs::remove(p))
                reply(250, "Deleted");
            else
                reply(550, "Can't delete");
        } else if (cmd == "MKD" || cmd == "XMKD") {
            const std::string p = resolve(arg);
            if (onVolume(p) && !isVolumeRoot(p) && fs::mkdir(p))
                reply(257, "\"" + p + "\" created");
            else
                reply(550, "Can't create directory");
        } else if (cmd == "RMD" || cmd == "XRMD") {
            const std::string p = resolve(arg);
            if (onVolume(p) && !isVolumeRoot(p) && isDir(p) && fs::remove(p))
                reply(250, "Removed");
            else
                reply(550, "Can't remove directory (not empty?)");
        } else if (cmd == "RNFR") {
            const std::string p = resolve(arg);
            fs::Entry e;
            if (onVolume(p) && !isVolumeRoot(p) && fs::stat(p, e)) {
                renameFrom = p;
                reply(350, "Ready for RNTO");
            } else {
                reply(550, "No such file or directory");
            }
        } else if (cmd == "RNTO") {
            const std::string p = resolve(arg);
            // Між томами (flash <-> sd) rename не вміє
            const char* va = fs::volumeOf(p);
            const bool sameVolume = va && va == fs::volumeOf(renameFrom);
            if (!renameFrom.empty() && sameVolume && !isVolumeRoot(p) && fs::rename(renameFrom, p))
                reply(250, "Renamed");
            else
                reply(553, "Can't rename");
            renameFrom.clear();
        } else if (cmd == "ABOR") {
            reply(226, "OK");
        } else if (cmd == "AUTH") {
            reply(502, "TLS not supported");
        } else {
            reply(502, "Command not implemented");
        }
        return true;
    }

    int ctrl;
    std::string peer;
    std::string line;
    std::string cwd = "/";
    std::string renameFrom;
    int pasv = -1;
    uint64_t rest = 0;
    bool loggedIn = false;
    std::string user;
    int failures = 0;
    uint32_t lastActivity = 0;
    char* buf = nullptr; // CHUNK, PSRAM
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
            log("[ftp] %s disconnected\n", peerIp.c_str());
        peerIp.clear();
    };

    for (;;) {
        if (server < 0) {
            Guard g;
            if (!on) {
                running = false;
                return;
            }
        }
        const bool want = wantListen();
        if (!want && server >= 0) {
            if (client >= 0)
                dropClient();
            net::close(server);
            server = -1;
            log("[ftp] stopped\n");
        } else if (want && server < 0) {
            server = net::listenTcp(PORT);
            if (server >= 0)
                log("[ftp] listening on port %d\n", PORT);
            else
                nilka::os::sleepMs(2000);
        }

        if (server >= 0) {
            std::string peer;
            const int c = net::accept(server, &peer);
            if (c >= 0) {
                if (client >= 0) {
                    const char busy[] = "421 Another session is active\r\n";
                    net::send(c, busy, sizeof(busy) - 1);
                    net::close(c);
                } else {
                    client = c;
                    {
                        Guard g;
                        peerIp = peer;
                    }
                    log("[ftp] %s connected\n", peer.c_str());
                    session = new Session(client, peer);
                }
            }
        }

        bool more = false;
        if (session && !(nilka::os::survive("ftp", [&] { more = session->poll(); }) && more))
            dropClient();

        nilka::os::sleepMs(POLL_MS);
    }
}

void startTask() {
    // під Guard
    if (running)
        return;
    running = true;
    // Буфер передачі й стек — у PSRAM; /flash — через VFS-проксі (os::runInternal)
    nilka::os::startTask("ftp", task, nullptr, 8 * 1024, 1, -1, true);
}

} // namespace

void begin() {
    Guard g;
    if (started)
        return;
    started = true;
    on = prefs::getInt(NS, "enabled", 0) != 0;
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
    if (!peerIp.empty())
        return "Client " + peerIp;
#ifdef NILKA_SIM
    return "ftp://127.0.0.1";
#else
    if (nilka::wifi::state() != nilka::wifi::State::Connected)
        return "Waiting for WiFi";
    return "ftp://" + nilka::wifi::ip();
#endif
}

} // namespace ftp
