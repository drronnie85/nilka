#include "client.h"

#include <string.h>

#include <nilka.h>

#include <net.h>

#include <algorithm>
#include <memory>
#include <vector>

#include "system/shell/commands.h"

namespace ssh {

namespace {

namespace fs = nilka::fs;
namespace net = nilka::net;
namespace crypto = nilka::crypto;
using nilka::os::millis;
using shell::Shell;

constexpr uint32_t WINDOW = NILKA_STACK(64, 8) * 1024; // скільки сервер може надіслати наперед
constexpr uint32_t MAX_DATA = NILKA_STACK(16, 4) * 1024; // даних у пакеті
constexpr uint32_t CONNECT_MS = 10000, REPLY_MS = 30000;
constexpr uint32_t ALIVE_MS = 30000, LOST_MS = 90000; // тиша: спитати сервер; вважати, що зв'язку немає
constexpr size_t MAX_TYPED = 4096; // набране, поки сервер не приймає
constexpr int TRIES = 3;
constexpr const char* MAGIC = "openssh-key-v1"; // далі — байт 0

std::string home(Shell& sh) {
    return sh.getenv("HOME") + "/.ssh";
}

std::string lower(std::string s) {
    for (char& c : s)
        c = char(tolower(uint8_t(c)));
    return s;
}

std::string word(const char*& p) {
    p += strspn(p, " \t\r\n");
    const size_t n = strcspn(p, " \t\r\n");
    p += n;
    return std::string(p - n, n);
}

struct File { // читання рядками
    FILE* f;
    char line[1024];
    explicit File(const std::string& path) : f(fs::open(path, "r")) {
    }
    ~File() {
        if (f)
            fclose(f);
    }
    bool next() {
        if (!f || !fgets(line, sizeof(line), f))
            return false;
        if (!strchr(line, '\n')) // задовгий рядок — решту пропустити
            for (int c; (c = fgetc(f)) != EOF && c != '\n';)
                ;
        return true;
    }
};

// Ім'я у known_hosts: порт не 22 — [host]:port
std::string knownName(const Target& t) {
    const std::string h = lower(t.host);
    return t.port == 22 ? h : "[" + h + "]:" + std::to_string(t.port);
}

bool hasName(const std::string& list, const std::string& name) {
    size_t i = 0;
    while (i <= list.size()) {
        const size_t e = std::min(list.find(',', i), list.size());
        if (list.compare(i, e - i, name) == 0)
            return true;
        i = e + 1;
    }
    return false;
}

std::string signAlg(const std::string& type) { // ssh-rsa — лише тип ключа; підпис — із SHA-2
    return type == "ssh-rsa" ? "rsa-sha2-256" : type;
}

// Рядок known_hosts: імена, тип, ключ. false — коментар, @cert-authority, @revoked, хешоване ім'я
bool parseKnown(const char* line, std::string& names, std::string& type, std::string& key) {
    names = word(line);
    if (names.empty() || names[0] == '#' || names[0] == '@' || names[0] == '|')
        return false;
    type = word(line);
    key = word(line);
    return !key.empty();
}

class Client : public Link {
public:
    Client(Shell& sh, const Target& t) : sh(sh), t(t) {
    }
    ~Client() override {
        tr.reset();
        if (sock >= 0)
            net::close(sock);
    }

    int run(const std::string& cmd, bool tty) {
        if (!connect() || !login() || !openSession(cmd.empty() ? "shell" : "exec", cmd, tty))
            return 255;
        return session(tty);
    }

    bool openSftp() {
        stream = true;
        if (!connect() || !login() || !openSession("subsystem", "sftp", false))
            return false;
        heard = asked = millis();
        while (!started)
            if (!step())
                return false;
        return true;
    }

    bool write(const Bytes& b) override {
        heard = millis();
        for (size_t at = 0; at < b.size();) {
            if (!sendWindow || !tr->ready()) {
                if (!step())
                    return false;
                continue;
            }
            const size_t n = std::min<size_t>(b.size() - at, std::min(sendWindow, maxPacket));
            tr->send(Writer(MSG_DATA).u32(chan).str(b.data() + at, n).b);
            at += n;
            sendWindow -= uint32_t(n);
        }
        return true;
    }

    bool read(size_t n, Bytes& out) override {
        heard = millis(); // тиша рахується від запиту
        while (got.size() - gotAt < n) {
            if (gotAt) {
                got.erase(0, gotAt);
                gotAt = 0;
            }
            if (!step())
                return false;
        }
        out.assign(got, gotAt, n);
        gotAt += n;
        return true;
    }

private:
    Shell& sh;
    const Target t;
    int sock = -1;
    std::unique_ptr<Transport> tr;
    uint32_t chan = 0; // номер каналу на сервері
    uint32_t sendWindow = 0, maxPacket = 0, recvWindow = WINDOW;
    std::string methods; // чим ще можна ввійти

    bool fail(const std::string& why) {
        sh.fail("ssh: %s\n", why.c_str());
        return false;
    }

    bool lost() {
        const std::string why = printable(tr->error());
        return fail(why.empty() ? "connection closed by " + t.host : t.host + ": " + why);
    }

    // Наступне повідомлення (до сеансу). false — повідомлено
    bool receive(Bytes& m) {
        const uint32_t start = millis();
        for (;;) {
            if (tr->next(m)) {
                if (uint8_t(m[0]) == MSG_AUTH_BANNER) {
                    Reader r(m, 1);
                    sh.term().print(printable(r.str()));
                    continue;
                }
                if (uint8_t(m[0]) == MSG_GLOBAL_REQUEST) {
                    global(m);
                    continue;
                }
                return true;
            }
            if (tr->dead())
                return lost();
            bool active = false;
            if (!tr->pump(active))
                return lost();
            if (sh.interrupted && sh.interrupted())
                return fail("interrupted");
            if (millis() - start > REPLY_MS)
                return fail(t.host + " does not answer");
            if (!active)
                nilka::os::sleepMs(5);
        }
    }

    void global(const Bytes& m) { // hostkeys-00@openssh.com, keepalive
        Reader r(m, 1);
        r.str();
        if (r.u8())
            tr->send(Writer(MSG_REQUEST_FAILURE).b);
    }

    bool connect() {
        // Знайомий хост: спершу тип ключа, який уже записано
        std::string algs, names, type, key;
        const std::string name = knownName(t);
        {
            File f(home(sh) + "/known_hosts");
            while (f.next())
                if (parseKnown(f.line, names, type, key) && supportedKey(signAlg(type)) && hasName(names, name) && !hasName(algs, signAlg(type)))
                    algs += (algs.empty() ? "" : ",") + signAlg(type);
        }
        for (const char* a : {"ssh-ed25519", "ecdsa-sha2-nistp256", "rsa-sha2-256", "rsa-sha2-512"})
            if (!hasName(algs, a))
                algs += (algs.empty() ? "" : ",") + std::string(a);
        std::string err;
        sock = net::connectTcp(t.host, uint16_t(t.port), CONNECT_MS, &err);
        if (sock < 0)
            return fail("connect to " + t.host + " port " + std::to_string(t.port) + ": " + err);
        tr.reset(new Transport(sock, algs));
        const uint32_t start = millis();
        while (!tr->ready()) {
            Bytes m;
            bool active = false;
            if (!tr->pump(active))
                return lost();
            tr->next(m);
            if (tr->dead())
                return lost();
            if (sh.interrupted && sh.interrupted())
                return fail("interrupted");
            if (millis() - start > REPLY_MS)
                return fail(t.host + " does not answer");
            if (!active)
                nilka::os::sleepMs(5);
        }
        return checkHost(name);
    }

    bool checkHost(const std::string& name) {
        const Bytes& blob = tr->hostKey();
        Reader r(blob);
        const std::string type = r.str(), b64 = crypto::base64Encode(blob.data(), blob.size());
        const char* shown = type == "ssh-ed25519" ? "ED25519" : type == "ssh-rsa" ? "RSA" : "ECDSA";
        const std::string path = home(sh) + "/known_hosts";
        std::string names, kind, key;
        bool changed = false;
        {
            File f(path);
            while (f.next())
                if (parseKnown(f.line, names, kind, key) && kind == type && hasName(names, name)) {
                    if (key == b64)
                        return true;
                    changed = true;
                }
        }
        if (changed) {
            sh.fail("ssh: THE HOST KEY OF %s HAS CHANGED\n"
                    "Someone may be intercepting the connection, or the host was reinstalled.\n"
                    "New %s key: %s\nIf you expected this: ssh-keygen -R '%s'\n",
                    t.host.c_str(), shown, fingerprint(blob).c_str(), name.c_str());
            return false;
        }
        if (t.check == Target::Strict)
            return fail("unknown host " + t.host + " (" + shown + " " + fingerprint(blob) + ")");
        if (t.check == Target::Ask) {
            if (!sh.interactive())
                return fail("unknown host " + t.host + ", nobody to ask (-o StrictHostKeyChecking=accept-new)");
            sh.term().printf("First connection to %s.\n%s key: %s\n", t.host.c_str(), shown, fingerprint(blob).c_str());
            std::string a;
            for (;;) {
                sh.term().print("Trust this host (yes/no)? ");
                if (!sh.readLine(a) || lower(a) == "no" || lower(a) == "n")
                    return fail("host key not accepted");
                if (lower(a) == "yes" || lower(a) == "y")
                    break;
            }
        }
        fs::mkdir(home(sh));
        FILE* f = fs::open(path, "a");
        const bool ok = f && fprintf(f, "%s %s %s\n", name.c_str(), type.c_str(), b64.c_str()) > 0;
        if (!f || !fs::close(f) || !ok)
            sh.err().print("ssh: warning: cannot write ~/.ssh/known_hosts\n");
        return true;
    }

    // ------------------------------------------------------------ вхід

    Writer request(const char* method) {
        Writer w(MSG_AUTH_REQUEST);
        w.str(t.user).str("ssh-connection").str(method);
        return w;
    }

    enum class Auth { Ok, No, Error };

    // Відповідь на спробу; INFO_REQUEST (keyboard-interactive) віддає в m
    Auth answer(Bytes& m) {
        if (!receive(m))
            return Auth::Error;
        const uint8_t k = uint8_t(m[0]);
        if (k == MSG_AUTH_SUCCESS)
            return Auth::Ok;
        if (k == MSG_AUTH_FAILURE) {
            Reader r(m, 1);
            methods = r.str();
            m.clear();
        }
        return Auth::No;
    }

    bool unlock(UserKey& k, const std::string& path) {
        if (!sh.interactive()) {
            sh.err().printf("ssh: %s: the key has a passphrase, nobody to ask\n", path.c_str());
            return false;
        }
        for (int i = 0; i < TRIES; i++) {
            std::string pass;
            if (!sh.readPassword(("Passphrase for " + path + ": ").c_str(), pass) || pass.empty())
                return false;
            sh.term().print("Unlocking the key..."); // на платі — кілька секунд
            const bool ok = k.unlock(pass);
            sh.term().print("\r\x1b[K");
            std::fill(pass.begin(), pass.end(), '\0');
            if (ok)
                return true;
            sh.term().print("Wrong passphrase.\n");
        }
        return false;
    }

    Auth tryKeys() {
        std::vector<std::string> files;
        if (!t.identity.empty())
            files.push_back(t.identity);
        else
            for (const char* n : {"/id_ed25519", "/id_ecdsa", "/id_rsa"})
                files.push_back(home(sh) + n);
        for (const std::string& path : files) {
            UserKey k;
            std::string err;
            if (!load(path, k, err)) {
                if (!err.empty() || !t.identity.empty())
                    sh.err().printf("ssh: %s: %s\n", path.c_str(), err.empty() ? "no such file" : err.c_str());
                continue;
            }
            Bytes m;
            if (k.locked) { // пароль питати, лише коли сервер цей ключ знає
                tr->send(request("publickey").u8(0).str(k.alg()).str(k.blob).b);
                const Auth a = answer(m);
                if (a != Auth::No)
                    return a;
                if (m.empty() || uint8_t(m[0]) != MSG_AUTH_PK_OK || !unlock(k, path))
                    continue;
            }
            Writer w = request("publickey");
            w.u8(1).str(k.alg()).str(k.blob);
            const Bytes sig = k.sign(Writer().str(tr->sessionId()).b + w.b);
            if (sig.empty())
                continue;
            tr->send(w.str(sig).b);
            const Auth a = answer(m);
            if (a != Auth::No)
                return a;
            if (!hasName(methods, "publickey"))
                break;
        }
        return Auth::No;
    }

    Auth interactive() { // keyboard-interactive (RFC 4256): питання ставить сервер (PAM, одноразові коди)
        Writer w = request("keyboard-interactive");
        tr->send(w.str("").str("").b);
        Bytes m;
        for (;;) {
            const Auth a = answer(m);
            if (a != Auth::No || m.empty())
                return a;
            if (uint8_t(m[0]) != MSG_AUTH_INFO_REQUEST) {
                fail("unexpected answer from " + t.host);
                return Auth::Error;
            }
            Reader r(m, 1);
            const std::string name = printable(r.str()), text = printable(r.str());
            r.str();
            const uint32_t n = r.u32();
            if (!r.ok || n > 16) {
                fail("bad answer from " + t.host);
                return Auth::Error;
            }
            if (!name.empty())
                sh.term().print(name + "\n");
            if (!text.empty())
                sh.term().print(text + "\n");
            Writer out(MSG_AUTH_INFO_RESPONSE);
            out.u32(n);
            for (uint32_t i = 0; i < n; i++) {
                const std::string q = "(" + t.user + "@" + t.host + ") " + printable(r.str());
                const bool echo = r.u8() != 0;
                std::string s;
                if (echo)
                    sh.term().print(q);
                if (!(echo ? sh.readLine(s) : sh.readPassword(q.c_str(), s)))
                    return Auth::Error;
                out.str(s);
                std::fill(s.begin(), s.end(), '\0');
            }
            tr->send(out.b);
        }
    }

    Auth password() {
        std::string s;
        if (!sh.readPassword((t.user + "@" + t.host + "'s password: ").c_str(), s))
            return Auth::Error;
        Writer w = request("password");
        tr->send(w.u8(0).str(s).b);
        std::fill(s.begin(), s.end(), '\0');
        Bytes m;
        const Auth a = answer(m);
        if (a == Auth::No && !m.empty()) { // сервер вимагає змінити пароль
            fail("the password has expired: change it on " + t.host);
            return Auth::Error;
        }
        return a;
    }

    bool login() {
        tr->send(Writer(MSG_SERVICE_REQUEST).str("ssh-userauth").b);
        Bytes m;
        if (!receive(m))
            return false;
        if (uint8_t(m[0]) != MSG_SERVICE_ACCEPT)
            return fail("unexpected answer from " + t.host);
        tr->send(request("none").b);
        Auth a = answer(m);
        if (a == Auth::No && hasName(methods, "publickey"))
            a = tryKeys();
        const bool ask = sh.interactive();
        for (int i = 0; a == Auth::No && ask && i < TRIES; i++) {
            const bool byKbd = hasName(methods, "keyboard-interactive");
            if (!byKbd && !hasName(methods, "password"))
                break;
            if (i)
                sh.term().print("Permission denied, please try again.\n");
            a = byKbd ? interactive() : password();
        }
        if (a == Auth::No)
            return fail(t.user + "@" + t.host + ": permission denied (" + printable(methods) + ")");
        return a == Auth::Ok;
    }

    // ------------------------------------------------------------ сеанс

    Writer channelRequest(const char* what, bool reply) {
        Writer w(MSG_CHANNEL_REQUEST);
        w.u32(chan).str(what).u8(reply ? 1 : 0);
        return w;
    }

    // what — shell, exec або subsystem; arg — команда чи ім'я підсистеми
    bool openSession(const char* what, const std::string& arg, bool tty) {
        tr->send(Writer(MSG_OPEN).str("session").u32(0).u32(WINDOW).u32(MAX_DATA).b);
        Bytes m;
        if (!receive(m))
            return false;
        Reader r(m, 1);
        r.u32();
        if (uint8_t(m[0]) != MSG_OPEN_OK) {
            r.u32();
            return fail(t.host + " refused a session: " + printable(r.str()));
        }
        chan = r.u32();
        sendWindow = r.u32();
        maxPacket = std::min(r.u32(), MAX_DATA);
        if (!r.ok || !maxPacket)
            return fail("bad answer from " + t.host);
        if (tty) {
            const int c = atoi(sh.getenv("COLUMNS").c_str()), rows = atoi(sh.getenv("LINES").c_str());
            Writer w = channelRequest("pty-req", false);
            tr->send(w.str("xterm-256color").u32(uint32_t(c > 0 ? c : 80)).u32(uint32_t(rows > 0 ? rows : 24)).u32(0).u32(0)
                         .str(Bytes(1, '\0')).b);
        }
        Writer w = channelRequest(what, true);
        if (!arg.empty())
            w.str(arg);
        tr->send(w.b);
        return true;
    }

    int status = -1; // -1 — сервер не сказав
    bool started = false, closed = false, eofSent = false, refused = false;
    char lastOut = 0; // останній байт виводу
    bool stream = false; // sftp: дані — в got, а не на екран
    Bytes got;
    size_t gotAt = 0;
    uint32_t heard = 0, asked = 0; // коли сервер озивався; коли питали, чи він там

    // Один крок обміну в режимі stream. false — зв'язку немає (повідомлено)
    bool step() {
        bool active = false;
        if (!tr->pump(active))
            return lost();
        Bytes m;
        while (!closed && tr->next(m)) {
            heard = millis();
            handle(m, false);
        }
        if (refused)
            return fail(t.host + " has no sftp");
        if (closed || tr->dead())
            return lost();
        const uint32_t now = millis();
        // ^C під час копіювання спиняє саме копіювання (Sftp); тут — коли сервер ще й мовчить
        if (now - heard > 3000 && sh.interrupted && sh.interrupted())
            return fail("interrupted");
        if (now - heard > LOST_MS)
            return fail(t.host + " does not answer");
        if (now - heard > ALIVE_MS && now - asked > ALIVE_MS && tr->ready()) {
            asked = now;
            tr->send(Writer(MSG_GLOBAL_REQUEST).str("keepalive@openssh.com").u8(1).b);
        }
        if (!active)
            nilka::os::sleepMs(2);
        return true;
    }

    // Вивід термінала: наш термінал \n робить \r\n, а повноекранним програмам самотній \n — це «рядок нижче, той самий
    // стовпець» (ESC D)
    void show(const Bytes& d) {
        std::string out;
        out.reserve(d.size() + 16);
        for (char c : d) {
            if (c == '\n' && lastOut != '\r')
                out += "\x1b" "D";
            else if (c == '\n') {
                if (!out.empty())
                    out.pop_back(); // \r додасть термінал
                out += c;
            } else
                out += c;
            lastOut = c;
        }
        sh.term().print(out);
    }

    void consumed(size_t n) {
        recvWindow -= std::min(recvWindow, uint32_t(n));
        if (recvWindow < WINDOW / 2 && !closed) {
            tr->send(Writer(MSG_WINDOW_ADJUST).u32(chan).u32(WINDOW - recvWindow).b);
            recvWindow = WINDOW;
        }
    }

    void handle(const Bytes& m, bool tty) {
        Reader r(m, 1);
        switch (uint8_t(m[0])) {
            case MSG_GLOBAL_REQUEST: global(m); break;
            case MSG_OPEN: { // пересилання портів, агент — не вміємо
                r.str();
                const uint32_t id = r.u32();
                tr->send(Writer(MSG_OPEN_FAILURE).u32(id).u32(1).str("not supported").str("").b);
                break;
            }
            case MSG_CHANNEL_SUCCESS: started = true; break;
            case MSG_CHANNEL_FAILURE: refused = true; break;
            case MSG_WINDOW_ADJUST: {
                r.u32();
                const uint32_t n = r.u32();
                sendWindow = n > UINT32_MAX - sendWindow ? UINT32_MAX : sendWindow + n;
                break;
            }
            case MSG_DATA:
            case MSG_EXT_DATA: {
                r.u32();
                const bool ext = uint8_t(m[0]) == MSG_EXT_DATA;
                if (ext)
                    r.u32();
                const Bytes d = r.str();
                if (stream && !ext)
                    got += d;
                else if (tty)
                    show(d);
                else
                    (ext ? sh.err() : sh.o()).write(d.data(), d.size());
                consumed(d.size());
                break;
            }
            case MSG_CHANNEL_REQUEST: {
                r.u32();
                const Bytes what = r.str();
                const bool reply = r.u8() != 0;
                if (what == "exit-status")
                    status = int(r.u32() & 255);
                else if (what == "exit-signal")
                    sh.err().print("ssh: the command was killed by " + printable(r.str()) + "\n");
                if (reply)
                    tr->send(Writer(MSG_CHANNEL_FAILURE).u32(chan).b);
                break;
            }
            case MSG_CLOSE:
                tr->send(Writer(MSG_CLOSE).u32(chan).b);
                closed = true;
                break;
            default: break;
        }
    }

    // Клавіші -> байти для сервера; ~. на початку рядка — обірвати. false — кінець
    std::string keys;
    bool lineStart = true, tilde = false, lastCr = false;
    bool typed(std::string& out) {
        size_t i = 0;
        while (i < keys.size()) {
            int rows = 0, cols = 0;
            const int seq = keys[i] == '\x1b' ? shell::resizeSequence(keys, i, rows, cols) : 0;
            if (seq < 0)
                break;
            if (seq > 0) {
                tr->send(channelRequest("window-change", false).u32(uint32_t(cols)).u32(uint32_t(rows)).u32(0).u32(0).b);
                i += size_t(seq);
                continue;
            }
            const char c = keys[i++];
            if (lastCr && (c == '\n' || !c)) { // CR LF, CR NUL від telnet — один Enter
                lastCr = false;
                continue;
            }
            lastCr = c == '\r';
            if (tilde) {
                tilde = false;
                if (c == '.')
                    return false;
                out += '~';
                if (c == '~')
                    continue;
            } else if (lineStart && c == '~') {
                tilde = true;
                lineStart = false;
                continue;
            }
            out += c;
            lineStart = c == '\r';
        }
        keys.erase(0, i);
        return true;
    }

    int session(bool tty) {
        std::string pending; // набране
        size_t inAt = 0; // sh.in: скільки надіслано
        heard = asked = millis();
        bool ok = true;
        if (tty) {
            sh.rawKeys = true;
            lastCr = true; // хвіст Enter, яким запустили команду
        }
        while (!closed) {
            bool active = false;
            if (!tr->pump(active)) {
                ok = false;
                break;
            }
            Bytes m;
            while (!closed && tr->next(m)) {
                heard = millis();
                handle(m, tty);
            }
            if (closed)
                break;
            if (tr->dead() || refused) {
                ok = false;
                break;
            }
            if (tty && pending.size() < MAX_TYPED) {
                uint8_t b[128];
                const int n = sh.readRaw(b, sizeof(b));
                if (n < 0) { // наш термінал закрили або kill
                    tr->disconnect(11, "closed by user");
                    break;
                }
                keys.append(reinterpret_cast<char*>(b), size_t(n));
                active = active || n;
                if (!keys.empty() && !typed(pending)) {
                    tr->disconnect(11, "closed by user");
                    break;
                }
            } else if (!tty && sh.interrupted && sh.interrupted()) {
                tr->disconnect(11, "closed by user");
                status = 130;
                break;
            }
            if (started && tr->ready()) {
                const std::string& src = tty || !sh.in ? pending : *sh.in;
                size_t& at = tty || !sh.in ? pendingAt : inAt;
                while (at < src.size() && sendWindow && !tr->dead()) {
                    const size_t n = std::min<size_t>(src.size() - at, std::min(sendWindow, maxPacket));
                    tr->send(Writer(MSG_DATA).u32(chan).str(src.data() + at, n).b);
                    at += n;
                    sendWindow -= uint32_t(n);
                    active = true;
                    if (!tty)
                        break; // між шматками — прочитати, що відповідає сервер
                }
                if (&src == &pending && at == src.size()) {
                    pending.clear();
                    at = 0;
                }
                if (!tty && !eofSent && at >= src.size()) {
                    tr->send(Writer(MSG_EOF).u32(chan).b);
                    eofSent = true;
                }
            }
            const uint32_t now = millis();
            if (now - heard > LOST_MS) {
                sh.err().printf("\nssh: %s does not answer\n", t.host.c_str());
                tr->disconnect(2, "timeout");
                break;
            }
            if (now - heard > ALIVE_MS && now - asked > ALIVE_MS && tr->ready()) {
                asked = now;
                tr->send(Writer(MSG_GLOBAL_REQUEST).str("keepalive@openssh.com").u8(1).b);
            }
            if (!active)
                nilka::os::sleepMs(5);
        }
        if (tty) {
            sh.rawKeys = false;
            // Обірвана повноекранна програма лишає інший екран, режими миші й клавіш, кольори, схований курсор
            sh.term().print("\x1b[?1049l\x1b[?1l\x1b[?1000l\x1b[?1002l\x1b[?1006l\x1b[?2004l\x1b[0m\x1b[?25h");
        }
        if (!ok) {
            if (refused)
                fail(t.host + " refused to start the command");
            else
                lost();
            status = 255;
        } else if (closed) {
            tr->disconnect(11, "done");
        }
        if (tty)
            sh.term().printf("\nConnection to %s closed.\n", t.host.c_str());
        return status < 0 ? (ok ? 0 : 255) : status;
    }
    size_t pendingAt = 0;
};

// Поле "key value" / "key = value" / key "value"
bool setting(const char* line, std::string& key, std::string& value) {
    const char* p = line + strspn(line, " \t");
    const size_t n = strcspn(p, " \t=\r\n");
    if (!n || *p == '#')
        return false;
    key = lower(std::string(p, n));
    p += n;
    p += strspn(p, " \t");
    if (*p == '=')
        p++;
    p += strspn(p, " \t");
    value.assign(p, strcspn(p, "\r\n"));
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
        value.pop_back();
    if (value.size() > 1 && value[0] == '"' && value.back() == '"')
        value = value.substr(1, value.size() - 2);
    return true;
}

} // namespace

std::string printable(const std::string& s) {
    std::string out;
    for (char c : s)
        if (uint8_t(c) >= 32 ? c != 127 : c == '\n' || c == '\t')
            out += c;
    return out;
}

void configure(Shell& sh, Target& t) {
    File f(home(sh) + "/config");
    bool on = true; // до першого Host — для всіх
    std::string key, value;
    while (f.next()) {
        if (!setting(f.line, key, value))
            continue;
        if (key == "host") {
            const char* p = value.c_str();
            on = false;
            bool never = false;
            for (std::string w = word(p); !w.empty(); w = word(p)) {
                const bool no = w[0] == '!';
                if (shell::globMatch(no ? w.substr(1) : w, t.alias))
                    (no ? never : on) = true;
            }
            on = on && !never;
        } else if (key == "match") {
            on = false; // умов не вміємо
        } else if (on) {
            if (key == "hostname" && t.host.empty())
                t.host = value;
            else if (key == "user" && t.user.empty())
                t.user = value;
            else if (key == "port" && !t.port)
                t.port = atoi(value.c_str());
            else if (key == "identityfile" && t.identity.empty())
                t.identity = value.compare(0, 2, "~/") == 0 ? sh.getenv("HOME") + value.substr(1) : value;
        }
    }
    if (t.host.empty())
        t.host = t.alias;
    if (t.user.empty())
        t.user = sh.getenv("USER");
    if (t.port <= 0 || t.port > 65535)
        t.port = 22;
}

// ---------------------------------------------------------------- ключі

namespace {

void wipe(std::string& s) {
    std::fill(s.begin(), s.end(), '\0');
}

Bytes edBlob(const uint8_t pub[32]) {
    return Writer().str("ssh-ed25519").str(pub, 32).b;
}

// Шифр закритої частини: ключ та IV — з пароля. Розмір b — кратний 16
bool passCipher(const std::string& name, bool encrypt, const std::string& pass, const Bytes& salt, uint32_t rounds, Bytes& b) {
    const size_t keyLen = name == "aes128-ctr" ? 16 : 32;
    uint8_t k[48];
    if (b.empty() || b.size() % 16 || rounds > 1000 || !crypto::bcryptPbkdf(pass, salt, rounds, k, keyLen + 16))
        return false;
    uint8_t* p = reinterpret_cast<uint8_t*>(&b[0]);
    bool ok = true;
    if (name == "aes256-cbc")
        ok = crypto::aesCbc(encrypt, k, 32, k + 32, p, p, b.size());
    else
        crypto::AesCtr(k, keyLen, k + keyLen).crypt(p, p, b.size());
    memset(k, 0, sizeof(k));
    return ok;
}

} // namespace

UserKey::~UserKey() {
    memset(seed, 0, sizeof(seed));
    memset(ec.priv, 0, sizeof(ec.priv));
}

const char* UserKey::type() const {
    return kind == Ed ? "ssh-ed25519" : kind == Ec ? "ecdsa-sha2-nistp256" : "ssh-rsa";
}

const char* UserKey::alg() const {
    return kind == Rsa ? "rsa-sha2-256" : type();
}

int UserKey::bits() const {
    if (kind != Rsa)
        return 256;
    Reader r(blob);
    r.str();
    r.str();
    crypto::RsaKey k;
    k.n = r.str();
    return int(k.bits());
}

Bytes UserKey::sign(const Bytes& data) const {
    uint8_t s[64];
    if (kind == Ed) {
        crypto::ed25519Sign(seed, pub, data.data(), data.size(), s);
        return Writer().str(type()).str(s, 64).b;
    }
    uint8_t h[32];
    crypto::sha256(data.data(), data.size(), h);
    if (kind == Rsa) {
        const Bytes sig = crypto::rsaSign(rsa, h);
        return sig.empty() ? "" : Writer().str(alg()).str(sig).b;
    }
    if (!crypto::p256Sign(ec, h, s))
        return "";
    return Writer().str(type()).str(Writer().mpint(s, 32).mpint(s + 32, 32).b).b;
}

std::string UserKey::line() const {
    return std::string(type()) + " " + crypto::base64Encode(blob.data(), blob.size()) + (comment.empty() ? "" : " " + comment);
}

void generate(UserKey& k) {
    k.kind = UserKey::Ed;
    crypto::random(k.seed, 32);
    crypto::ed25519Public(k.seed, k.pub);
    k.blob = edBlob(k.pub);
}

bool UserKey::parse(const Bytes& priv) {
    Reader p(priv);
    const uint32_t c1 = p.u32(), c2 = p.u32();
    if (!p.ok || c1 != c2 || p.str() != type())
        return false;
    if (kind == Ed) {
        const Bytes open = p.str();
        Bytes sec = p.str();
        if (!p.ok || open.size() != 32 || sec.size() != 64)
            return false;
        memcpy(seed, sec.data(), 32);
        memcpy(pub, open.data(), 32);
        wipe(sec);
    } else if (kind == Ec) {
        p.str();
        const Bytes open = p.str();
        if (!p.mpint32(ec.priv) || open.size() != 65)
            return false;
        memcpy(ec.pub, open.data(), 65);
    } else {
        for (std::string* s : {&rsa.n, &rsa.e, &rsa.d, &rsa.iqmp, &rsa.p, &rsa.q})
            *s = p.str();
        if (!p.ok || rsa.d.empty() || rsa.p.empty() || rsa.q.empty())
            return false;
    }
    comment = printable(p.str());
    locked = false;
    return true;
}

bool UserKey::unlock(const std::string& pass) {
    Bytes b = sealed;
    const bool ok = passCipher(cipher, false, pass, salt, rounds, b) && parse(b);
    wipe(b);
    return ok;
}

bool load(const std::string& path, UserKey& k, std::string& err) {
    std::string text, raw;
    {
        File f(path);
        if (!f.f)
            return false;
        bool inside = false;
        while (f.next()) {
            if (strncmp(f.line, "-----BEGIN ", 11) == 0) {
                inside = strstr(f.line, "OPENSSH PRIVATE KEY") != nullptr;
                if (!inside) {
                    err = "not an OpenSSH key (convert it on a computer: ssh-keygen -p -f FILE)";
                    return false;
                }
            } else if (strncmp(f.line, "-----END", 8) == 0) {
                break;
            } else if (inside && text.size() < 8192) {
                text.append(f.line, strcspn(f.line, "\r\n"));
            }
        }
    }
    err = "bad private key";
    const size_t magic = strlen(MAGIC) + 1;
    const bool decoded = crypto::base64Decode(text, raw);
    wipe(text);
    if (!decoded || raw.size() < magic || memcmp(raw.data(), MAGIC, magic) != 0)
        return false;
    Reader r(raw, magic);
    k.cipher = r.str();
    const Bytes kdf = r.str(), options = r.str();
    const uint32_t n = r.u32();
    k.blob = r.str();
    Bytes priv = r.str();
    wipe(raw);
    if (!r.ok || n != 1)
        return false;
    const Bytes type = Reader(k.blob).str();
    if (type == "ssh-ed25519") {
        k.kind = UserKey::Ed;
    } else if (type == "ecdsa-sha2-nistp256") {
        k.kind = UserKey::Ec;
    } else if (type == "ssh-rsa") {
        k.kind = UserKey::Rsa;
        if (k.bits() < 2048 || k.bits() > 4096) {
            err = "RSA keys must be 2048 to 4096 bits";
            return false;
        }
    } else {
        err = "only ed25519, ecdsa (nistp256) and RSA keys are supported";
        return false;
    }
    k.locked = k.cipher != "none";
    if (k.locked) {
        Reader o(options);
        k.salt = o.str();
        k.rounds = o.u32();
        if (kdf != "bcrypt" || !o.ok || (k.cipher != "aes256-ctr" && k.cipher != "aes128-ctr" && k.cipher != "aes256-cbc")) {
            err = "unsupported key encryption: " + printable(k.cipher);
            return false;
        }
        k.sealed = priv;
        File f(path + ".pub"); // підпис — під паролем; відкритий він лише тут
        if (f.next()) {
            const char* p = f.line;
            word(p);
            word(p);
            p += strspn(p, " \t");
            k.comment = printable(std::string(p, strcspn(p, "\r\n")));
        }
    } else {
        const bool ok = k.parse(priv);
        wipe(priv);
        if (!ok)
            return false;
    }
    err.clear();
    return true;
}

bool save(const std::string& path, const UserKey& k, const std::string& pass) {
    uint32_t check;
    crypto::random(&check, 4);
    Writer p;
    p.u32(check).u32(check).str(k.type());
    if (k.kind == UserKey::Ed)
        p.str(k.pub, 32).str(Bytes(reinterpret_cast<const char*>(k.seed), 32) + Bytes(reinterpret_cast<const char*>(k.pub), 32));
    else if (k.kind == UserKey::Ec)
        p.str("nistp256").str(k.ec.pub, 65).mpint(k.ec.priv, 32);
    else
        for (const std::string* s : {&k.rsa.n, &k.rsa.e, &k.rsa.d, &k.rsa.iqmp, &k.rsa.p, &k.rsa.q})
            p.str(*s);
    p.str(k.comment);
    for (uint8_t i = 1; p.b.size() % (pass.empty() ? 8 : 16); i++)
        p.u8(i);
    Writer w;
    w.b.assign(MAGIC, strlen(MAGIC) + 1);
    if (pass.empty()) {
        w.str("none").str("none").str("");
    } else {
        constexpr uint32_t ROUNDS = 16;
        Bytes salt(16, '\0');
        crypto::random(&salt[0], salt.size());
        if (!passCipher("aes256-ctr", true, pass, salt, ROUNDS, p.b))
            return false;
        w.str("aes256-ctr").str("bcrypt").str(Writer().str(salt).u32(ROUNDS).b);
    }
    w.u32(1).str(k.blob).str(p.b);
    wipe(p.b);
    std::string b = crypto::base64Encode(w.b.data(), w.b.size());
    wipe(w.b);
    fs::mkdir(fs::parent(path));
    const std::string fresh = path + ".new"; // старий ключ — доки новий не записано весь
    FILE* f = fs::open(fresh, "w");
    if (!f)
        return false;
    bool ok = fputs("-----BEGIN OPENSSH PRIVATE KEY-----\n", f) >= 0;
    for (size_t i = 0; i < b.size(); i += 70)
        ok = ok && fprintf(f, "%.70s\n", b.c_str() + i) > 0;
    ok = ok && fputs("-----END OPENSSH PRIVATE KEY-----\n", f) >= 0;
    ok = fs::close(f) && ok;
    wipe(b);
    fs::Entry e;
    if (ok && fs::stat(path, e))
        ok = fs::remove(path);
    if (!ok || !fs::rename(fresh, path)) {
        if (!ok)
            fs::remove(fresh);
        return false;
    }
    if (!(f = fs::open(path + ".pub", "w")))
        return false;
    ok = fprintf(f, "%s\n", k.line().c_str()) > 0;
    return fs::close(f) && ok;
}

int forget(Shell& sh, const std::string& host) {
    const std::string path = home(sh) + "/known_hosts";
    std::string keep, names, type, key;
    int n = 0;
    {
        File f(path);
        while (f.next()) {
            if (parseKnown(f.line, names, type, key) && hasName(names, lower(host)))
                n++;
            else
                keep += f.line;
        }
    }
    if (!n)
        return 0;
    FILE* f = fs::open(path, "w");
    if (!f)
        return -1;
    const bool ok = fwrite(keep.data(), 1, keep.size(), f) == keep.size();
    return fs::close(f) && ok ? n : -1;
}

int run(Shell& sh, const Target& t, const std::string& cmd, bool tty) {
    std::unique_ptr<Client> c(new Client(sh, t));
    return c->run(cmd, tty);
}

std::unique_ptr<Link> openSftp(Shell& sh, const Target& t) {
    std::unique_ptr<Client> c(new Client(sh, t));
    if (!c->openSftp())
        return nullptr;
    return c;
}

} // namespace ssh
