#include "ssh.h"

#include <string.h>

#include <nilka.h>

#include <crypto.h>
#include <net.h>

#include <algorithm>
#include <memory>
#include <vector>

#include "pipe.h"
#include "services/network/network.h"
#include "system/procs.h"
#include "system/shell/terminal.h"
#include "system/users.h"
#include "transport.h"

namespace ssh {

namespace {

namespace fs = nilka::fs;
namespace net = nilka::net;
namespace prefs = nilka::prefs;
namespace crypto = nilka::crypto;
using nilka::os::log;
using nilka::os::millis;

const char* NS = "ssh";
constexpr uint32_t POLL_MS = 10;
constexpr uint32_t IDLE_TIMEOUT_MS = 15 * 60 * 1000;
constexpr uint32_t LOGIN_TIMEOUT_MS = 60 * 1000; // від з'єднання до входу
constexpr int MAX_AUTH_FAILURES = 6;
constexpr int MAX_AUTH_REQUESTS = 30; // разом із пробами ключів
constexpr int MAX_SESSIONS = 3;
constexpr uint32_t WINDOW = 64 * 1024; // скільки клієнт може надіслати наперед
constexpr uint32_t MAX_DATA = 16 * 1024; // даних у пакеті
constexpr size_t MAX_STDIN = 4 * 1024 * 1024; // ssh HOST CMD < файл (як конвеєр оболонки)
constexpr uint32_t STDIN_WAIT_MS = 200; // чи є у команди без pty ввід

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
bool started = false;
bool running = false; // слухач живий
int port = 0; // під mtx: на якому слухає
std::vector<std::string> peers; // під mtx: адреси відкритих сеансів
HostKeys keys; // заповнює слухач до першого з'єднання
bool haveKeys = false;

bool wantListen() {
    Guard g;
#ifdef NILKA_SIM
    return on;
#else
    // і на точці налаштування: плата без екрана й мережі лишається досяжною
    return on && (nilka::wifi::state() == nilka::wifi::State::Connected || nilka::wifi::apActive());
#endif
}

std::string fingerprint(const Bytes& blob) {
    uint8_t h[32];
    crypto::sha256(blob.data(), blob.size(), h);
    std::string s = crypto::base64Encode(h, 32);
    while (!s.empty() && s.back() == '=')
        s.pop_back();
    return "SHA256:" + s;
}

// Ключі хоста — у NVS (не на картці: її можна вийняти, а ключ не має мінятись разом із нею)
bool loadKeys() {
    if (haveKeys)
        return true;
    std::string ed, ec;
    bool fresh = false;
    if (!crypto::fromHex(prefs::getString(NS, "ed25519"), ed) || ed.size() != 32) {
        crypto::random(keys.edSeed, 32);
        fresh = true;
        if (!prefs::putString(NS, "ed25519", crypto::toHex(keys.edSeed, 32)))
            return false;
    } else {
        memcpy(keys.edSeed, ed.data(), 32);
    }
    crypto::ed25519Public(keys.edSeed, keys.edPub);
    if (!crypto::fromHex(prefs::getString(NS, "ecdsa"), ec) || ec.size() != sizeof(keys.ec)) {
        fresh = true;
        if (!crypto::p256Generate(keys.ec) || !prefs::putString(NS, "ecdsa", crypto::toHex(&keys.ec, sizeof(keys.ec))))
            return false;
    } else {
        memcpy(&keys.ec, ec.data(), sizeof(keys.ec));
    }
    log("[ssh] %shost key: ED25519 %s, ECDSA %s\n", fresh ? "new " : "", fingerprint(keys.edBlob()).c_str(),
        fingerprint(keys.ecBlob()).c_str());
    return haveKeys = true;
}

// Чи є ключ у ~/.ssh/authorized_keys. Рядки з опціями (command=..., from=...) пропускаємо: обмежень не вміємо,
// а пускати без них — дати більше, ніж дозволено
bool authorized(const users::User& user, const Bytes& alg, const Bytes& blob) {
    FILE* f = fs::open(user.home + "/.ssh/authorized_keys", "r");
    if (!f)
        return false;
    bool found = false;
    char line[2048];
    while (!found && fgets(line, sizeof(line), f)) {
        const char* sep = " \t\r\n";
        char* type = line + strspn(line, sep);
        if (*type == '#' || !*type)
            continue;
        char* end = type + strcspn(type, sep);
        if (Bytes(type, size_t(end - type)) != alg)
            continue;
        char* key = end + strspn(end, sep);
        Bytes b;
        found = crypto::base64Decode(std::string(key, strcspn(key, sep)), b) && b == blob;
    }
    fclose(f);
    return found;
}

struct Exec {
    std::shared_ptr<Pipe> pipe;
    std::string cmd; // "" — оболонка без pty: команди — увесь stdin
    users::User user;
    bool pty;
    int cols, rows;
    bool sftp;
};

// Увесь stdin до EOF; false — задовгий або розрив
bool collect(Pipe& p, std::string& data) {
    char b[1024];
    for (;;) {
        const int n = p.stop() ? -1 : p.read(b, sizeof(b));
        if (n < 0)
            return !p.stop();
        if (n == 0)
            nilka::os::sleepMs(5);
        data.append(b, size_t(n));
        if (data.size() > MAX_STDIN)
            return false;
    }
}

int runExec(Exec& x) {
    Pipe& p = *x.pipe;
    PipeOutput out(x.pipe, false, x.pty, true), err(x.pipe, true, false, true);
    shell::Output& term = x.pty ? static_cast<shell::Output&>(out) : err;
    fs::Entry e;
    const std::string cwd = fs::stat(x.user.home, e) && e.dir ? x.user.home : "/";
    if (x.sftp)
        return sftp(p, cwd);
    std::string data;
    if (x.cmd.empty()) {
        if (!collect(p, x.cmd))
            return 1;
    } else {
        shell::Shell sh(err); // scp: слова команди — як розгорне оболонка (лапки, ~, маски)
        sh.cwd = cwd;
        const size_t sp = x.cmd.find(' ');
        if (x.cmd.substr(0, sp) == "scp") {
            std::vector<bool> wild;
            shell::Args a = shell::split(sh.expand(x.cmd), &wild);
            a = shell::globArgs(sh, a, wild);
            a.erase(a.begin());
            return scp(p, a, cwd);
        }
    }
    auto env = shell::Shell::defaultEnv();
    if (x.pty && x.cols > 0 && x.rows > 0) {
        env["COLUMNS"] = std::to_string(x.cols);
        env["LINES"] = std::to_string(x.rows);
    }
    // Без pty ввід — файл чи конвеєр клієнта (ssh HOST 'cat > f' < f): зібрати цілком, як stdin конвеєра. Нічого не
    // прийшло за STDIN_WAIT_MS — у клієнта, мабуть, клавіатура: команда читає її сама
    bool piped = false;
    if (!x.pty) {
        const uint32_t t = millis();
        while (!piped && !p.stop() && millis() - t < STDIN_WAIT_MS) {
            {
                std::lock_guard<std::mutex> l(p.m);
                piped = p.eof || !p.in.empty();
            }
            if (!piped)
                nilka::os::sleepMs(5);
        }
        if (piped && !collect(p, data)) {
            err.print("ssh: input is too long\n");
            return 1;
        }
    }
    auto tty = [&p](int timeoutMs) -> int {
        const uint32_t t = millis();
        for (;;) {
            uint8_t c;
            const int n = p.stop() ? -1 : p.read(&c, 1);
            if (n > 0)
                return c;
            if (p.stop())
                return -2;
            if (timeoutMs >= 0 && millis() - t >= uint32_t(timeoutMs))
                return -1;
            nilka::os::sleepMs(5);
        }
    };
    return shell::Shell::runChild(x.cmd, term, &out, piped ? &data : nullptr, cwd, env, [&p] { return p.stop(); }, tty);
}

void execTask(void* arg) {
    std::unique_ptr<Exec> x(static_cast<Exec*>(arg));
    nilka::os::setUid(x->user.uid);
    std::shared_ptr<Pipe> p = x->pipe;
    const std::string title = x->sftp ? "sftp" : x->cmd.empty() ? "sh" : x->cmd.size() > 60 ? x->cmd.substr(0, 57) + "..." : x->cmd;
    const int pid = procs::add("cmd", title, [p] { p->killed = true; });
    if (!nilka::os::survive("ssh command", [&] { p->status = runExec(*x); }))
        p->status = 126;
    procs::remove(pid);
    x.reset();
    p->done = true;
}

// З'єднання: вхід, один канал-сеанс
class Session {
public:
    Session(int sock, const std::string& peer)
        : tr(sock, keys), peer(peer), ip(peer.substr(0, peer.find(':'))), begun(millis()), lastInput(begun) {
    }

    ~Session() {
        if (pipe)
            pipe->closed = true; // команда побачить розрив і закінчиться сама
    }

    // false — кінець; active — щось зроблено (не спати)
    bool poll(bool& active) {
        if (!tr.pump(active))
            return false;
        Bytes m;
        while (tr.next(m)) {
            lastInput = millis();
            handle(m);
        }
        if (tr.dead())
            return false;
        if (!authed) {
            if (millis() - begun > LOGIN_TIMEOUT_MS) {
                tr.disconnect(2, "login timeout");
                return false;
            }
            return true;
        }
        if (open)
            service(active);
        const bool busy = term ? term->busy() : pipe && !pipe->done && !sftpMode;
        if (busy)
            lastInput = millis();
        if (millis() - lastInput > IDLE_TIMEOUT_MS) {
            tr.disconnect(11, "idle timeout");
            return false;
        }
        return !tr.dead();
    }

    void stop() {
        tr.disconnect(11, "server stopped");
    }
    const std::string& error() const {
        return tr.error();
    }

private:
    Transport tr;
    std::string peer, ip;
    uint32_t begun, lastInput;
    bool authed = false, authService = false;
    int failures = 0, requests = 0;
    users::User user;
    bool byPassword = false;

    bool open = false; // канал
    bool sftpMode = false; // простій рахуємо: клієнт може тримати сеанс відкритим без діла
    bool launched = false, eofSent = false, closeSent = false;
    uint32_t chan = 0; // номер каналу в клієнта
    uint32_t sendWindow = 0, maxPacket = 0;
    uint32_t recvWindow = 0;
    bool pty = false;
    int cols = 0, rows = 0;
    std::shared_ptr<Pipe> pipe;
    std::unique_ptr<PipeOutput> termOut;
    std::unique_ptr<shell::Terminal> term;

    void handle(const Bytes& m) {
        const uint8_t t = uint8_t(m[0]);
        if (t == MSG_SERVICE_REQUEST) {
            Reader r(m, 1);
            const Bytes s = r.str();
            if (s != "ssh-userauth" || authed)
                return tr.disconnect(7, "service not available");
            authService = true;
            tr.send(Writer(MSG_SERVICE_ACCEPT).str(s).b);
        } else if (t == MSG_AUTH_REQUEST) {
            if (!authService)
                return tr.disconnect(2, "no auth service");
            if (!authed) // після входу — мовчки ігнорувати (RFC 4252 5.1)
                auth(m);
        } else if (!authed) {
            tr.disconnect(2, "not authenticated");
        } else if (t == MSG_GLOBAL_REQUEST) {
            Reader r(m, 1);
            r.str(); // keepalive@openssh.com, tcpip-forward... — не вміємо, але відповісти треба
            if (r.u8())
                tr.send(Writer(MSG_REQUEST_FAILURE).b);
        } else if (t >= MSG_OPEN && t <= MSG_CHANNEL_FAILURE) {
            channel(t, m);
        }
    }

    // ------------------------------------------------------------ вхід

    void authFailed(bool counts) {
        if (counts && ++failures >= MAX_AUTH_FAILURES)
            return tr.disconnect(14, "too many authentication failures");
        tr.send(Writer(MSG_AUTH_FAILURE).str("publickey,password").u8(0).b);
    }

    void auth(const Bytes& m) {
        Reader r(m, 1);
        const Bytes name = r.str(), service = r.str(), method = r.str();
        if (!r.ok || service != "ssh-connection")
            return tr.disconnect(2, "bad auth request");
        if (++requests > MAX_AUTH_REQUESTS)
            return tr.disconnect(14, "too many authentication requests");
        users::User who;
        const bool known = users::find(name, who) && users::enabled(name);
        if (method == "password") {
            const bool change = r.u8() != 0;
            const Bytes pass = r.str();
            if (r.ok && !change && users::checkRemote(name, pass, ip) && known) {
                byPassword = true;
                return accept(who, "password");
            }
            log("[ssh %s] login failed: %s\n", peer.c_str(), printable(name).c_str());
            nilka::os::sleepMs(1000);
            return authFailed(true);
        }
        if (method == "publickey") {
            const bool hasSig = r.u8() != 0;
            const Bytes alg = r.str(), blob = r.str();
            if (!r.ok || !supportedKey(alg) || !known || !authorized(who, alg, blob))
                return authFailed(false);
            if (!hasSig) // проба: цей ключ підійде
                return tr.send(Writer(MSG_AUTH_PK_OK).str(alg).str(blob).b);
            const Bytes sig = r.str();
            const Bytes data = Writer().str(tr.sessionId()).u8(MSG_AUTH_REQUEST).str(name).str(service).str(method).u8(1).str(alg).str(blob).b;
            if (r.ok && verifySignature(alg, blob, sig, data))
                return accept(who, "publickey " + fingerprint(blob));
            log("[ssh %s] bad key signature: %s\n", peer.c_str(), printable(name).c_str());
            return authFailed(true);
        }
        authFailed(false); // none та інші
    }

    static std::string printable(std::string s) { // ім'я від клієнта — у журнал
        s.resize(std::min<size_t>(s.size(), 32));
        for (char& c : s)
            if (uint8_t(c) < 32 || c == 127)
                c = '?';
        return s;
    }

    void accept(const users::User& u, const std::string& how) {
        user = u;
        authed = true;
        log("[ssh %s] %s logged in (%s)\n", peer.c_str(), u.name.c_str(), how.c_str());
        tr.send(Writer(MSG_AUTH_SUCCESS).b);
    }

    // ------------------------------------------------------------ канал

    void channel(uint8_t t, const Bytes& m) {
        Reader r(m, 1);
        if (t == MSG_OPEN) {
            const Bytes type = r.str();
            const uint32_t id = r.u32(), window = r.u32(), packet = r.u32();
            if (!r.ok)
                return tr.disconnect(2, "bad channel open");
            if (type != "session" || open || packet < 256) {
                const bool known = type == "session";
                return tr.send(Writer(MSG_OPEN_FAILURE).u32(id).u32(known ? 4 : 1)
                                   .str(known ? "one session per connection" : "not supported").str("").b);
            }
            chan = id;
            sendWindow = window;
            maxPacket = std::min(packet, MAX_DATA);
            recvWindow = WINDOW;
            open = true;
            launched = eofSent = closeSent = pty = sftpMode = false;
            pipe = std::make_shared<Pipe>();
            return tr.send(Writer(MSG_OPEN_OK).u32(id).u32(0).u32(WINDOW).u32(MAX_DATA).b);
        }
        if (r.u32() != 0 || !r.ok || !open)
            return; // закритий канал: запізніле повідомлення
        switch (t) {
            case MSG_WINDOW_ADJUST: {
                const uint32_t n = r.u32();
                sendWindow = n > UINT32_MAX - sendWindow ? UINT32_MAX : sendWindow + n;
                break;
            }
            case MSG_DATA: {
                const Bytes d = r.str();
                if (!r.ok || d.size() > recvWindow)
                    return tr.disconnect(2, "window exceeded");
                recvWindow -= uint32_t(d.size());
                std::lock_guard<std::mutex> l(pipe->m);
                pipe->in += d;
                break;
            }
            case MSG_EXT_DATA: // від клієнта не буває; вікно все одно витрачає
                r.u32();
                recvWindow -= std::min(recvWindow, uint32_t(r.str().size()));
                break;
            case MSG_EOF: {
                std::lock_guard<std::mutex> l(pipe->m);
                pipe->eof = true;
                break;
            }
            case MSG_CLOSE:
                closeChannel();
                break;
            case MSG_CHANNEL_REQUEST: {
                const Bytes type = r.str();
                const bool reply = r.u8() != 0;
                const bool ok = r.ok && request(type, r);
                if (reply)
                    tr.send(Writer(ok ? MSG_CHANNEL_SUCCESS : MSG_CHANNEL_FAILURE).u32(chan).b);
                if (ok && term && !termStarted)
                    startTerminal(); // після відповіді: вивід — уже в канал
                break;
            }
            default:
                break;
        }
    }

    bool termStarted = false;

    void startTerminal() {
        termStarted = true;
        if (byPassword && users::defaultPassword(user.name))
            termOut->print("\x1b[33mWarning: the default password is in use \xE2\x80\x94 change it with passwd\x1b[0m\n");
        term->resize(cols, rows);
        term->start();
    }

    bool request(const Bytes& type, Reader& r) {
        if (type == "pty-req") {
            r.str(); // TERM
            cols = int(r.u32());
            rows = int(r.u32());
            return pty = r.ok && !launched;
        }
        if (type == "window-change") {
            cols = int(r.u32());
            rows = int(r.u32());
            if (r.ok && term)
                term->resize(cols, rows);
            return r.ok;
        }
        if (type == "signal") {
            const Bytes s = r.str();
            if (s == "INT" || s == "TERM" || s == "KILL" || s == "HUP") {
                if (term)
                    term->key(0x03);
                else
                    pipe->killed = true;
            }
            return true;
        }
        if (launched)
            return false;
        if (type == "shell" && pty) {
            launched = true;
            termOut.reset(new PipeOutput(pipe, false, true, false));
            term.reset(new shell::Terminal(*termOut, user.name, "ssh " + peer));
            termStarted = false;
            return true;
        }
        if (type == "shell" || type == "exec" || type == "subsystem") {
            Bytes cmd = type == "shell" ? "" : r.str();
            if (!r.ok || (type == "exec" && cmd.empty()) || (type == "subsystem" && cmd != "sftp"))
                return false;
            sftpMode = type == "subsystem";
            launched = true;
            log("[ssh %s] %s: %s\n", peer.c_str(), user.name.c_str(), cmd.empty() ? "(script)" : printable(cmd).c_str());
            // Стек: shell + fs + Lua, як таск "cmd" термінала
            auto* x = new Exec{pipe, cmd, user, pty, cols, rows, sftpMode};
            if (nilka::os::startTask("cmd", execTask, x, shell::STACK, 1, -1, true))
                return true;
            delete x; // бракує пам'яті: клієнт побачить відмову, а не вічне чекання
            launched = false;
            return false;
        }
        return false; // env, x11-req, auth-agent-req
    }

    // Дані каналу в обидва боки
    void service(bool& active) {
        if (term && termStarted) {
            term->poll();
            uint8_t b[256];
            int n;
            while (term->alive() && (n = pipe->read(b, sizeof(b))) > 0) {
                active = true;
                for (int i = 0; i < n && term->alive(); i++)
                    term->key(b[i]);
            }
            bool eof;
            {
                std::lock_guard<std::mutex> l(pipe->m);
                eof = pipe->eof && pipe->in.empty();
            }
            if (!term->alive() || (eof && !term->busy())) {
                pipe->status = term->shell().status;
                pipe->done = true;
            }
        }
        // Вікно клієнта: прочитане звільняє місце
        uint32_t back = 0;
        {
            std::lock_guard<std::mutex> l(pipe->m);
            if (pipe->taken >= WINDOW / 4) {
                back = uint32_t(pipe->taken);
                pipe->taken = 0;
            }
        }
        if (back) {
            recvWindow += back;
            tr.send(Writer(MSG_WINDOW_ADJUST).u32(chan).u32(back).b);
        }
        const bool finished = pipe->done; // спершу прапорець, потім залишок виводу
        bool empty = flush(pipe->out, false, active);
        empty = flush(pipe->errOut, true, active) && empty;
        if (finished && empty && !closeSent && tr.ready()) {
            tr.send(Writer(MSG_CHANNEL_REQUEST).u32(chan).str("exit-status").u8(0).u32(uint32_t(pipe->status.load())).b);
            tr.send(Writer(MSG_EOF).u32(chan).b);
            tr.send(Writer(MSG_CLOSE).u32(chan).b);
            closeSent = true;
        }
    }

    // Порція виводу в межах вікна; true — більше нема
    bool flush(std::string& src, bool err, bool& active) {
        for (int i = 0; i < 4; i++) {
            Bytes d;
            {
                std::lock_guard<std::mutex> l(pipe->m);
                if (src.empty())
                    return true;
                const size_t n = std::min<size_t>(src.size(), std::min(sendWindow, maxPacket));
                if (!n || closeSent || !tr.ready())
                    return false;
                d.assign(src, 0, n);
                src.erase(0, n);
            }
            sendWindow -= uint32_t(d.size());
            active = true;
            Writer w(err ? MSG_EXT_DATA : MSG_DATA);
            w.u32(chan);
            if (err)
                w.u32(1); // SSH_EXTENDED_DATA_STDERR
            tr.send(w.str(d).b);
        }
        std::lock_guard<std::mutex> l(pipe->m);
        return src.empty();
    }

    void closeChannel() {
        if (!closeSent)
            tr.send(Writer(MSG_CLOSE).u32(chan).b);
        pipe->closed = true;
        term.reset(); // задачі сеансу перериваються (SIGHUP)
        termOut.reset();
        pipe.reset();
        open = false;
    }
};

struct SessionStart {
    int sock;
    std::string peer;
};

void sessionTask(void* p) {
    std::unique_ptr<SessionStart> st(static_cast<SessionStart*>(p));
    const int sock = st->sock;
    const std::string peer = st->peer;
    st.reset();
    log("[ssh] %s connected\n", peer.c_str());
    nilka::os::survive("ssh", [&] {
        std::unique_ptr<Session> s(new Session(sock, peer));
        bool active = false;
        while (s->poll(active)) {
            if (!wantListen()) {
                s->stop();
                break;
            }
            if (!active)
                nilka::os::sleepMs(POLL_MS);
            active = false;
        }
        if (!s->error().empty())
            log("[ssh %s] %s\n", peer.c_str(), s->error().c_str());
    });
    net::close(sock);
    log("[ssh] %s disconnected\n", peer.c_str());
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
                running = false;
                return;
            }
        }
        const bool want = wantListen();
        if (!want && server >= 0) {
            net::close(server); // сеанси закриються самі (wantListen)
            server = -1;
            Guard g;
            port = 0;
            log("[ssh] stopped\n");
        } else if (want && server < 0) {
            int at = PORT;
            if (loadKeys()) {
                server = net::listenTcp(PORT);
#ifdef NILKA_SIM
                if (server < 0) // на ПК може працювати власний sshd
                    server = net::listenTcp(uint16_t(at = 2222));
#endif
            }
            if (server >= 0) {
                Guard g;
                port = at;
                log("[ssh] listening on port %d\n", at);
            } else {
                nilka::os::sleepMs(2000);
            }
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
                    const char busy[] = "nilka: too many sessions\r\n"; // рядок до версії — клієнт покаже з -v
                    net::send(c, busy, sizeof(busy) - 1);
                    net::close(c);
                } else {
                    auto* start = new SessionStart{c, peer};
                    if (!nilka::os::startTask("ssh", sessionTask, start, NILKA_STACK(24 * 1024, 14 * 1024), 1, -1, true)) {
                        delete start; // стек не виділився: місце сеансу — назад
                        net::close(c);
                        Guard g;
                        peers.erase(std::find(peers.begin(), peers.end(), peer));
                    }
                }
            }
        }
        nilka::os::sleepMs(20);
    }
}

void startTask() { // під Guard
    if (running)
        return;
    running = true;
    nilka::os::startTask("sshd", task, nullptr, NILKA_STACK(10 * 1024, 6 * 1024), 1, -1, true); // стек — ключі хоста (ed25519)
}

} // namespace

void begin() {
    Guard g;
    if (started)
        return;
    started = true;
    on = prefs::getInt(NS, "enabled", 1) != 0;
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
    network::announce();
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
    return "ssh -p " + std::to_string(port) + " 127.0.0.1";
#else
    if (nilka::wifi::state() != nilka::wifi::State::Connected)
        return nilka::wifi::apActive() ? "ssh " + nilka::wifi::apIp() : "Waiting for WiFi";
    return "ssh " + nilka::wifi::ip();
#endif
}

} // namespace ssh
