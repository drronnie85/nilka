// SFTP версії 3 (draft-ietf-secsh-filexfer-02), клієнт: команди scp і sftp. Зв'язок — Link (client.cpp).
#include <string.h>

#include <nilka.h>

#include <algorithm>
#include <deque>
#include <functional>
#include <memory>
#include <vector>

#include "client.h"

namespace ssh {

namespace {

namespace fs = nilka::fs;
using nilka::os::millis;
using shell::Shell;

constexpr uint8_t FXP_INIT = 1, FXP_VERSION = 2, FXP_OPEN = 3, FXP_CLOSE = 4, FXP_READ = 5, FXP_WRITE = 6, FXP_LSTAT = 7,
                  FXP_OPENDIR = 11, FXP_READDIR = 12, FXP_REMOVE = 13, FXP_MKDIR = 14, FXP_RMDIR = 15, FXP_REALPATH = 16,
                  FXP_STAT = 17, FXP_RENAME = 18, FXP_STATUS = 101, FXP_HANDLE = 102, FXP_DATA = 103, FXP_NAME = 104,
                  FXP_ATTRS = 105;
constexpr uint32_t OPEN_READ = 1, OPEN_WRITE = 2 | 8 | 16; // write | creat | trunc
constexpr uint32_t OK = 0, END = 1;
// Шматок файлу й скільки їх у дорозі: разом — не більше вікна каналу
constexpr uint32_t CHUNK = NILKA_STACK(15 * 1024, 3 * 1024);
constexpr size_t FLIGHT = NILKA_STACK(4, 2);
constexpr uint32_t MAX_REPLY = 256 * 1024; // OpenSSH не шле більше
constexpr int MAX_DEPTH = 16;

struct Attrs {
    bool dir = false, link = false, sized = false;
    uint64_t size = 0;
};

struct Item {
    std::string name, longName;
    Attrs a;
};

std::string base(const std::string& path) {
    return path.substr(path.rfind('/') + 1); // немає — npos + 1 = 0
}

std::string join(const std::string& dir, const std::string& name) {
    return dir.empty() || (!name.empty() && name[0] == '/') ? name : dir.back() == '/' ? dir + name : dir + "/" + name;
}

std::string dirOf(const std::string& path) {
    const size_t i = path.rfind('/');
    return i == std::string::npos ? "" : path.substr(0, i ? i : 1);
}

bool isMask(const std::string& s) {
    return s.find_first_of("*?[") != std::string::npos;
}

// Папка сама по собі: копіюється її вміст, а не вона
bool nameless(const std::string& name) {
    return name.empty() || name == "." || name == "..";
}

std::string trimmed(std::string p) {
    while (p.size() > 1 && p.back() == '/')
        p.pop_back();
    return p;
}

bool localDir(const std::string& p) {
    fs::Entry e;
    return p == "/" || (fs::stat(p, e) && e.dir);
}

class Sftp {
public:
    Sftp(Shell& sh, const char* who) : sh(sh), who(who) {
    }

    bool open(const Target& t) {
        link = openSftp(sh, t);
        if (!link)
            return false;
        Writer w(FXP_INIT);
        w.u32(3);
        Bytes m;
        if (!link->write(Writer().str(w.b).b) || !packet(m))
            return alive = false;
        if (uint8_t(m[0]) != FXP_VERSION) {
            say("bad answer from " + t.host);
            return alive = false;
        }
        return true;
    }

    bool alive = true; // зв'язок є
    int failed = 0; // помилок з файлами
    bool quiet = false;

    bool stopped() {
        return !alive || (sh.interrupted && sh.interrupted());
    }

    void say(const std::string& text) {
        clearLine();
        sh.err().print(std::string(who) + ": " + text + "\n");
        failed++;
    }

    std::string realPath(const std::string& p) {
        std::vector<Item> v;
        Bytes m;
        if (!ask(FXP_REALPATH, Writer().str(p).b, m) || !names(m, v) || v.empty())
            return "";
        return v[0].name;
    }

    // Немає — false, помилку не повідомляє
    bool stat(const std::string& p, Attrs& a, bool follow = true) {
        Bytes m;
        if (!ask(follow ? FXP_STAT : FXP_LSTAT, Writer().str(p.empty() ? "." : p).b, m) || uint8_t(m[0]) != FXP_ATTRS)
            return false;
        Reader r(m, 5);
        a = attrs(r);
        return r.ok;
    }

    // Вміст папки шматками, як їх шле сервер
    bool list(const std::string& dir, const std::function<bool(std::vector<Item>&)>& fn) {
        Bytes m, h;
        if (!ask(FXP_OPENDIR, Writer().str(dir.empty() ? "." : dir).b, m) || !handle(m, h))
            return error(dir.empty() ? "." : dir, m);
        bool ok = true;
        while (ok && !stopped()) {
            if (!ask(FXP_READDIR, Writer().str(h).b, m))
                return false;
            std::vector<Item> v;
            if (!names(m, v)) {
                if (code(m) != END)
                    ok = error(dir, m);
                break;
            }
            Bytes().swap(m);
            v.erase(std::remove_if(v.begin(), v.end(),
                                   [](const Item& i) { return nameless(i.name) || i.name.find_first_of("/\\") != std::string::npos; }),
                    v.end());
            ok = fn(v);
        }
        ask(FXP_CLOSE, Writer().str(h).b, m);
        return ok && !stopped();
    }

    // Проста дія: видалити, створити папку, перейменувати
    bool act(uint8_t op, const std::string& path, const std::string& to = "") {
        Writer w;
        w.str(path);
        if (op == FXP_RENAME)
            w.str(to);
        else if (op == FXP_MKDIR)
            w.u32(4).u32(0755); // права
        Bytes m;
        if (!ask(op, w.b, m))
            return false;
        return code(m) == OK || error(path, m);
    }

    // Маска в імені (не в папках) -> шляхи; без маски — сам шлях
    bool expand(const std::string& path, std::vector<std::string>& out) {
        const std::string mask = base(path), dir = dirOf(path);
        if (!isMask(mask)) {
            out.push_back(path);
            return true;
        }
        const size_t had = out.size();
        const bool ok = list(dir, [&](std::vector<Item>& v) {
            for (const Item& i : v)
                if ((i.name[0] != '.' || mask[0] == '.') && shell::globMatch(mask, i.name))
                    out.push_back(join(dir, i.name));
            return true;
        });
        std::sort(out.begin() + long(had), out.end());
        if (ok && out.size() == had)
            say(path + ": no match");
        return ok && out.size() > had;
    }

    // Файли й папки з хоста -> to (локальний повний шлях)
    void download(const std::vector<std::string>& from, const std::string& to, bool recursive) {
        std::vector<std::string> all;
        for (const std::string& f : from)
            if (!stopped())
                expand(f, all);
        const bool into = localDir(to);
        if (!into && (all.size() > 1 || to.back() == '/')) {
            if (!all.empty())
                say(to + ": no such directory");
            return;
        }
        for (const std::string& f : all) {
            if (stopped())
                return;
            Attrs a;
            const std::string path = trimmed(f), name = base(path);
            if (!stat(path, a)) {
                if (alive)
                    say(path + ": no such file");
                continue;
            }
            if (name.find('\\') != std::string::npos) {
                say(path + ": bad file name");
                continue;
            }
            const std::string dst = into && !nameless(name) ? fs::join(to, name) : trimmed(to);
            if (!a.dir)
                fetch(path, dst, a);
            else if (recursive)
                fetchDir(path, dst);
            else
                say(path + ": is a directory (-r copies it)");
        }
    }

    // Локальні файли й папки -> to на хості
    void upload(const std::vector<std::string>& from, const std::string& to, bool recursive) {
        Attrs a;
        const bool into = to.empty() || (stat(to, a) && a.dir);
        if (!alive)
            return;
        if (!into && (from.size() > 1 || to.back() == '/'))
            return say(to + ": no such directory");
        for (const std::string& f : from) {
            if (stopped())
                return;
            // "ТЕКА/." — її вміст: ім'я лишається порожнім, а сам шлях — без крапки (FAT такого не знаходить)
            const std::string name = base(trimmed(f)), path = shell::resolvePath("/", f);
            fs::Entry e;
            if (path != "/" && !fs::stat(path, e)) {
                say(path + ": no such file");
                continue;
            }
            const std::string dst = into && !nameless(name) ? join(to, name) : to.empty() ? "." : trimmed(to);
            if (path != "/" && !e.dir)
                store(path, dst, e.size);
            else if (recursive)
                storeDir(path, dst);
            else
                say(path + ": is a directory (-r copies it)");
        }
    }

private:
    Shell& sh;
    const char* who;
    std::unique_ptr<Link> link;
    uint32_t lastId = 0;

    bool packet(Bytes& m) {
        Bytes n;
        if (!alive || !link->read(4, n))
            return alive = false;
        const uint32_t len = Reader(n).u32();
        if (len < 5 || len > MAX_REPLY) {
            say("bad answer");
            return alive = false;
        }
        return link->read(len, m) || (alive = false);
    }

    uint32_t send(uint8_t op, const Bytes& body) {
        Writer w;
        w.b.reserve(9 + body.size());
        w.u32(uint32_t(5 + body.size())).u8(op).u32(++lastId);
        w.b += body;
        if (alive && !link->write(w.b))
            alive = false;
        return lastId;
    }

    static uint32_t idOf(const Bytes& m) {
        return Reader(m, 1).u32();
    }

    bool ask(uint8_t op, const Bytes& body, Bytes& m) {
        const uint32_t id = send(op, body);
        if (!packet(m))
            return false;
        if (idOf(m) == id)
            return true;
        say("bad answer");
        return alive = false;
    }

    static uint32_t code(const Bytes& m) { // не STATUS — неочікувана відповідь
        return m.size() >= 9 && uint8_t(m[0]) == FXP_STATUS ? Reader(m, 5).u32() : UINT32_MAX;
    }

    bool error(const std::string& path, const Bytes& m) {
        if (!alive)
            return false;
        const uint32_t c = code(m);
        std::string text = c == 2 ? "no such file" : c == 3 ? "permission denied" : c == 8 ? "not supported" : "";
        if (text.empty() && c != UINT32_MAX) {
            Reader r(m, 9);
            text = printable(r.str());
        }
        say(printable(path) + ": " + (text.empty() ? "failed" : text));
        return false;
    }

    static bool handle(const Bytes& m, Bytes& h) {
        Reader r(m, 5);
        h = r.str();
        return uint8_t(m[0]) == FXP_HANDLE && r.ok;
    }

    static Attrs attrs(Reader& r) {
        Attrs a;
        const uint32_t flags = r.u32();
        if (flags & 1) {
            a.size = uint64_t(r.u32()) << 32;
            a.size |= r.u32();
            a.sized = true;
        }
        if (flags & 2) {
            r.u32();
            r.u32();
        }
        if (flags & 4) {
            const uint32_t type = r.u32() & 0170000;
            a.dir = type == 0040000;
            a.link = type == 0120000;
        }
        if (flags & 8) {
            r.u32();
            r.u32();
        }
        if (flags & 0x80000000u)
            for (uint32_t n = r.u32(); n && r.ok; n--) {
                r.str();
                r.str();
            }
        return a;
    }

    static bool names(const Bytes& m, std::vector<Item>& v) {
        if (uint8_t(m[0]) != FXP_NAME)
            return false;
        Reader r(m, 5);
        for (uint32_t n = r.u32(); n && r.ok; n--) {
            Item i;
            i.name = r.str();
            i.longName = r.str();
            i.a = attrs(r);
            if (r.ok)
                v.push_back(std::move(i));
        }
        return r.ok;
    }

    // ------------------------------------------------------------ хід копіювання: рядок, що переписується

    uint32_t began = 0, shown = 0;
    bool lineOpen = false;

    void clearLine() {
        if (lineOpen)
            sh.term().print("\r\x1b[K");
        lineOpen = false;
    }

    void progress(const std::string& path, uint64_t done, uint64_t total, bool end) {
        if (quiet || !sh.outTty())
            return;
        const uint32_t now = millis();
        if (!end && (now - shown < 500 || now - began < 500))
            return;
        shown = now;
        const uint32_t ms = std::max<uint32_t>(now - began, 1);
        std::string tail = "  " + fs::formatSize(done);
        if (!end && total)
            tail += "  " + std::to_string(int(std::min<uint64_t>(done * 100 / total, 100))) + "%";
        if (ms >= 500)
            tail += "  " + fs::formatSize(done * 1000 / ms) + "/s";
        const int cols = atoi(sh.getenv("COLUMNS").c_str());
        const size_t room = size_t(cols > 30 ? cols - 1 : 79);
        std::string name = printable(base(path));
        if (name.size() + tail.size() > room) { // не посеред символу UTF-8
            size_t cut = room > tail.size() + 2 ? room - tail.size() - 2 : 0;
            while (cut && (uint8_t(name[cut]) & 0xC0) == 0x80)
                cut--;
            name = name.substr(0, cut) + "..";
        }
        sh.term().print("\r" + name + tail + "\x1b[K" + (end ? "\n" : ""));
        lineOpen = !end;
    }

    void start() {
        began = shown = millis();
    }

    // ------------------------------------------------------------ файли

    bool closeRemote(const Bytes& h, const std::string& path) {
        Bytes m;
        return ask(FXP_CLOSE, Writer().str(h).b, m) && (code(m) == OK || error(path, m));
    }

    struct Request {
        uint32_t id;
        uint64_t at;
        uint32_t n;
    };

    static Writer place(const Bytes& h, uint64_t at) {
        Writer w;
        w.str(h).u32(uint32_t(at >> 32)).u32(uint32_t(at));
        return w;
    }

    bool fetch(const std::string& from, const std::string& to, const Attrs& a) {
        if (localDir(to)) {
            say(to + ": is a directory");
            return false;
        }
        Bytes m, h;
        if (!ask(FXP_OPEN, Writer().str(from).u32(OPEN_READ).u32(0).b, m) || !handle(m, h))
            return error(from, m);
        FILE* f = fs::open(to, "wb");
        if (!f) {
            say(to + ": cannot write");
            closeRemote(h, from);
            return false;
        }
        start();
        std::deque<Request> sent;
        uint64_t next = 0, done = 0;
        bool ok = true, end = false;
        const char* bad = nullptr;
        for (;;) {
            const bool go = ok && !end && !bad && !stopped();
            while (go && sent.size() < FLIGHT && alive) {
                sent.push_back({send(FXP_READ, place(h, next).u32(CHUNK).b), next, CHUNK});
                next += CHUNK;
            }
            if (sent.empty() || !packet(m))
                break;
            const uint32_t id = idOf(m);
            const auto it = std::find_if(sent.begin(), sent.end(), [id](const Request& r) { return r.id == id; });
            if (it == sent.end()) {
                say("bad answer");
                alive = false;
                break;
            }
            Request r = *it;
            sent.erase(it);
            if (uint8_t(m[0]) != FXP_DATA) {
                if (code(m) == END)
                    end = true;
                else if (ok)
                    ok = error(from, m);
                continue;
            }
            Reader in(m, 5);
            const Bytes d = in.str();
            if (!in.ok || d.empty() || d.size() > r.n) {
                bad = "bad answer";
                continue;
            }
            if (!ok || bad)
                continue;
            if ((r.at != uint64_t(ftell(f)) && fseek(f, long(r.at), SEEK_SET) != 0) || fwrite(d.data(), 1, d.size(), f) != d.size())
                bad = "cannot write (no space left?)";
            done += d.size();
            r.at += d.size();
            r.n -= uint32_t(d.size());
            if (r.n && !bad && !(a.sized && r.at >= a.size)) // дали менше, ніж просили: решту — ще раз
                sent.push_back({send(FXP_READ, place(h, r.at).u32(r.n).b), r.at, r.n});
            progress(from, done, a.size, false);
        }
        if (!fs::close(f) && !bad)
            bad = "cannot write (no space left?)";
        if (alive)
            closeRemote(h, from);
        if (bad)
            say(to + ": " + bad);
        ok = ok && !bad && end && alive;
        if (ok)
            progress(from, done, a.size, true);
        else if (alive && !bad && stopped())
            say(from + ": interrupted, " + fs::formatSize(done) + " copied");
        return ok;
    }

    bool store(const std::string& from, const std::string& to, uint64_t size) {
        FILE* f = fs::open(from, "rb");
        if (!f) {
            say(from + ": cannot read");
            return false;
        }
        Bytes m, h;
        if (!ask(FXP_OPEN, Writer().str(to).u32(OPEN_WRITE).u32(4).u32(0644).b, m) || !handle(m, h)) {
            fclose(f);
            return error(to, m);
        }
        start();
        std::string buf(CHUNK, '\0');
        size_t flying = 0;
        uint64_t at = 0;
        bool ok = true, end = false, broken = false;
        for (;;) {
            while (ok && !end && alive && flying < FLIGHT && !stopped()) {
                const size_t n = fread(&buf[0], 1, CHUNK, f);
                if (!n) {
                    end = true;
                    broken = ferror(f) != 0;
                    break;
                }
                send(FXP_WRITE, place(h, at).str(buf.data(), n).b);
                at += n;
                flying++;
            }
            if (!flying || !packet(m))
                break;
            flying--;
            if (code(m) != OK && ok)
                ok = error(to, m);
            progress(from, at, size, false);
        }
        fclose(f);
        if (alive)
            ok = closeRemote(h, to) && ok;
        if (broken)
            say(from + ": read error");
        ok = ok && end && !broken && alive;
        if (ok)
            progress(from, at, size, true);
        else if (alive && !broken && !end && stopped())
            say(from + ": interrupted, " + fs::formatSize(at) + " copied");
        return ok;
    }

    struct Pair {
        std::string from, to;
        int depth;
    };

    void fetchDir(const std::string& from, const std::string& to) {
        std::vector<Pair> todo{{from, to, 0}};
        while (!todo.empty() && !stopped()) {
            const Pair p = todo.back();
            todo.pop_back();
            if (!localDir(p.to) && !fs::mkdir(p.to)) {
                say(p.to + ": cannot create the directory");
                continue;
            }
            list(p.from, [&](std::vector<Item>& v) {
                for (Item& i : v) {
                    if (stopped())
                        return false;
                    const std::string path = join(p.from, i.name), dst = fs::join(p.to, i.name);
                    if (i.a.link && (!stat(path, i.a) || i.a.dir)) { // посилання на папку може вести по колу
                        if (alive)
                            say(path + ": link skipped");
                        continue;
                    }
                    if (!i.a.dir)
                        fetch(path, dst, i.a);
                    else if (p.depth < MAX_DEPTH)
                        todo.push_back({path, dst, p.depth + 1});
                    else
                        say(path + ": too deep");
                }
                return true;
            });
        }
    }

    void storeDir(const std::string& from, const std::string& to) {
        std::vector<Pair> todo{{from, to, 0}};
        while (!todo.empty() && !stopped()) {
            const Pair p = todo.back();
            todo.pop_back();
            Attrs a;
            if (!(stat(p.to, a) && a.dir) && !act(FXP_MKDIR, p.to))
                continue;
            std::vector<fs::Entry> v;
            if (!fs::list(p.from, v)) {
                say(p.from + ": cannot read");
                continue;
            }
            for (const fs::Entry& e : v) {
                if (stopped())
                    return;
                const std::string path = fs::join(p.from, e.name), dst = join(p.to, e.name);
                if (!e.dir)
                    store(path, dst, e.size);
                else if (p.depth < MAX_DEPTH)
                    todo.push_back({path, dst, p.depth + 1});
                else
                    say(path + ": too deep");
            }
        }
    }
};

// ~ на хості: сервер sftp починає з домашньої папки
std::string fromHome(const std::string& p) {
    return p == "~" ? "." : p.compare(0, 2, "~/") == 0 ? (p.size() == 2 ? "." : p.substr(2)) : p;
}

// Слова рядка: лапки й \ — як в оболонці. false — лапки не закрито
bool words(const std::string& s, std::vector<std::string>& out) {
    char quote = 0;
    bool open = false;
    for (size_t i = 0; i < s.size(); i++) {
        const char c = s[i];
        if (!quote && (c == ' ' || c == '\t')) {
            open = false;
            continue;
        }
        if (!open)
            out.emplace_back();
        open = true;
        if (c == quote)
            quote = 0;
        else if (!quote && (c == '"' || c == '\''))
            quote = c;
        else if (c == '\\' && quote != '\'' && i + 1 < s.size())
            out.back() += s[++i];
        else
            out.back() += c;
    }
    return !quote;
}

constexpr const char* HELP =
    "ls [-l] [PATH]           list the host's files\n"
    "cd PATH, pwd             directory on the host\n"
    "get [-r] PATH [LOCAL]    copy from the host\n"
    "put [-r] LOCAL [PATH]    copy to the host\n"
    "mkdir PATH, rmdir PATH   directories on the host\n"
    "rm PATH                  delete a file on the host\n"
    "rename OLD NEW           rename on the host\n"
    "lls, lcd, lpwd           the same on this device\n"
    "exit\n";

class Browser {
public:
    explicit Browser(Shell& sh) : sh(sh), s(sh, "sftp"), local(sh.cwd) {
    }

    int run(const Target& t, const std::string& dir) {
        if (!s.open(t))
            return 255;
        cwd = s.realPath(".");
        if (!s.alive)
            return 255;
        if (!dir.empty() && !cd(fromHome(dir)))
            return s.alive ? 1 : 255;
        if (sh.in) { // команди з файлу чи конвеєра: перша помилка — кінець
            size_t at = 0;
            while (at < sh.in->size()) {
                const size_t e = std::min(sh.in->find('\n', at), sh.in->size());
                std::string l = sh.in->substr(at, e - at);
                at = e + 1;
                if (!l.empty() && l.back() == '\r')
                    l.pop_back();
                const bool more = line(l);
                if (s.failed || s.stopped())
                    return s.alive ? 1 : 255;
                if (!more)
                    break;
            }
            return 0;
        }
        if (!sh.interactive()) {
            sh.fail("sftp: no terminal\n");
            return 1;
        }
        std::string l;
        do {
            sh.term().print("sftp> ");
            if (!sh.readLine(l)) {
                break;
            }
        } while (line(l) && s.alive);
        return s.alive ? 0 : 255;
    }

private:
    Shell& sh;
    Sftp s;
    std::string cwd, local;

    std::string there(const std::string& p) const {
        const std::string q = fromHome(p);
        return q != p ? q : join(cwd, p); // ~ — від домашньої, а не від cwd
    }
    std::string here(const std::string& p) const {
        return shell::resolvePath(local, p == "~" || p.compare(0, 2, "~/") == 0 ? sh.getenv("HOME") + p.substr(1) : p);
    }

    bool cd(const std::string& p) {
        const std::string path = s.realPath(p);
        Attrs a;
        if (path.empty() || !s.stat(path, a) || !a.dir) {
            if (s.alive)
                s.say(printable(p) + ": no such directory");
            return false;
        }
        cwd = path;
        return true;
    }

    void ls(const std::string& path, bool full) {
        Attrs a;
        std::string dir = path, mask;
        if (isMask(base(path))) {
            mask = base(path);
            dir = dirOf(path);
        } else if (!s.stat(path, a)) {
            if (s.alive)
                s.say(printable(path) + ": no such file");
            return;
        } else if (!a.dir) {
            sh.o().print(printable(path) + "  " + fs::formatSize(a.size) + "\n");
            return;
        }
        std::vector<Item> all;
        s.list(dir, [&](std::vector<Item>& v) {
            for (Item& i : v)
                if (mask.empty() || shell::globMatch(mask, i.name)) {
                    if (!full)
                        std::string().swap(i.longName);
                    all.push_back(std::move(i));
                }
            return true;
        });
        std::sort(all.begin(), all.end(), [](const Item& x, const Item& y) { return x.name < y.name; });
        for (const Item& i : all)
            sh.o().print(printable(full && !i.longName.empty() ? i.longName : i.name + (i.a.dir ? "/" : "")) + "\n");
    }

    bool line(const std::string& text) { // false — вийти
        std::vector<std::string> w;
        if (!words(text, w)) {
            s.say("unclosed quote");
            return true;
        }
        if (w.empty() || w[0][0] == '#')
            return true;
        const std::string cmd = w[0];
        bool recursive = false, full = false;
        size_t i = 1;
        for (; i < w.size() && w[i].size() > 1 && w[i][0] == '-'; i++) {
            recursive |= w[i].find('r') != std::string::npos;
            full |= w[i].find('l') != std::string::npos;
        }
        w.erase(w.begin(), w.begin() + long(i));
        const size_t n = w.size();
        if (cmd == "exit" || cmd == "quit" || cmd == "bye")
            return false;
        if (cmd == "help" || cmd == "?")
            sh.o().print(HELP);
        else if (cmd == "pwd")
            sh.o().print(printable(cwd) + "\n");
        else if (cmd == "lpwd")
            sh.o().print(local + "\n");
        else if (cmd == "ls" && n < 2)
            ls(n ? there(w[0]) : cwd, full);
        else if (cmd == "cd" && n < 2)
            cd(n ? there(w[0]) : ".");
        else if (cmd == "lcd" && n < 2) {
            const std::string p = here(n ? w[0] : "~");
            if (localDir(p))
                local = p;
            else
                s.say(p + ": no such directory");
        } else if (cmd == "lls" && n < 2) {
            std::vector<fs::Entry> v;
            const std::string p = here(n ? w[0] : ".");
            if (!fs::list(p, v))
                s.say(p + ": cannot read");
            for (const fs::Entry& e : v)
                sh.o().print(e.name + (e.dir ? "/" : "") + "\n");
        } else if (cmd == "get" && (n == 1 || n == 2)) {
            s.download({there(w[0])}, here(n == 2 ? w[1] : ".") + (n == 2 && w[1].back() == '/' ? "/" : ""), recursive);
        } else if (cmd == "put" && (n == 1 || n == 2)) {
            std::vector<std::string> from;
            const std::string p = here(w[0]), mask = base(p);
            if (isMask(mask)) {
                std::vector<fs::Entry> v;
                fs::list(fs::parent(p), v);
                for (const fs::Entry& e : v)
                    if (shell::globMatch(mask, e.name))
                        from.push_back(fs::join(fs::parent(p), e.name));
            } else {
                from.push_back(p);
            }
            if (from.empty())
                s.say(p + ": no match");
            else
                s.upload(from, n == 2 ? there(w[1]) : cwd, recursive);
        } else if (cmd == "mkdir" && n == 1) {
            s.act(FXP_MKDIR, there(w[0]));
        } else if (cmd == "rmdir" && n == 1) {
            s.act(FXP_RMDIR, there(w[0]));
        } else if (cmd == "rm" && n == 1) {
            std::vector<std::string> v;
            s.expand(there(w[0]), v);
            for (const std::string& p : v)
                if (!s.stopped())
                    s.act(FXP_REMOVE, p);
        } else if (cmd == "rename" && n == 2) {
            s.act(FXP_RENAME, there(w[0]), there(w[1]));
        } else {
            s.say(cmd + ": unknown command or wrong arguments (help)");
        }
        if (s.alive && !sh.in && s.stopped())
            sh.resetInput(); // ^C спинило лише цю дію
        return true;
    }
};

} // namespace

int copy(Shell& sh, const Target& t, const Copy& c) {
    Sftp s(sh, "scp");
    s.quiet = c.quiet;
    if (!s.open(t))
        return 255;
    if (c.upload) {
        s.upload(c.from, fromHome(c.to), c.recursive);
    } else {
        std::vector<std::string> from;
        for (const std::string& f : c.from)
            from.push_back(f.empty() ? "." : fromHome(f));
        s.download(from, c.to, c.recursive);
    }
    return !s.alive ? 255 : s.stopped() ? 130 : s.failed ? 1 : 0;
}

int browse(Shell& sh, const Target& t, const std::string& dir) {
    return std::unique_ptr<Browser>(new Browser(sh))->run(t, dir);
}

} // namespace ssh
