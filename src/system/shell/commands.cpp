// Аплети оболонки (busybox-подібні). Кожен: void(Shell&, const Args&); args[0] — ім'я команди.
#include "commands.h"

#include <algorithm>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <memory>
#include <utility>

#include <nilka.h>

#if NILKA_HAS_DISPLAY
#include "apps/usbdrive/usbdriveapp.h"
#include "system/appmanager.h"
#endif
#include "apps/luarunner/luarunner.h"
#include "system/memguard.h"
#include "system/uiopen.h"
#include "system/perm.h"
#include "system/procs.h"
#include "system/users.h"
#include "system/ui.h"
#include "system/lua/runtime.h"
#include "system/keepawake.h"
#include "system/screen.h"
#include "system/screenshot.h"
#include "system/version.h"

namespace shell {

namespace fs = nilka::fs;
namespace wifi = nilka::wifi;

namespace {

// ---------------------------------------------------------------- утиліти

bool isRoot(const std::string& p) {
    return p == "/";
}

bool isDir(const std::string& p) {
    if (isRoot(p))
        return true;
    fs::Entry e;
    return fs::stat(p, e) && e.dir;
}

// Прапорці на кшталт -l, -r, -n 10; решта — операнди
struct Opts {
    std::string flags;
    Args rest;
    int n = -1;
};

Opts parse(const Args& a, bool takesN = false) {
    Opts o;
    for (size_t i = 1; i < a.size(); i++) {
        if (takesN && a[i] == "-n" && i + 1 < a.size()) {
            o.n = atoi(a[++i].c_str());
        } else if (a[i].size() > 1 && a[i][0] == '-' && o.rest.empty()) {
            o.flags += a[i].substr(1);
        } else {
            o.rest.push_back(a[i]);
        }
    }
    return o;
}

bool has(const Opts& o, char f) {
    return o.flags.find(f) != std::string::npos;
}

bool need(Shell& sh, const Args& a, size_t n) {
    if (a.size() > n)
        return true;
    const Command* c = findCommand(a[0]);
    sh.fail("usage: %s\n", c ? c->usage : a[0].c_str());
    return false;
}

FILE* openOrComplain(Shell& sh, const std::string& path, const char* mode) {
    FILE* f = fs::open(path, mode);
    if (!f)
        sh.fail("%s: %s\n", path.c_str(), openError(path, mode));
    return f;
}

bool copyFile(const std::string& from, const std::string& to) {
    FILE* in = fs::open(from, "rb");
    if (!in)
        return false;
    FILE* out = fs::open(to, "wb");
    if (!out) {
        fclose(in);
        return false;
    }
    char buf[1024];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
    fclose(in);
    return fs::close(out) && ok;
}

// Якщо ціль — папка, копіюємо/переносимо всередину під тим самим ім'ям
std::string targetPath(const std::string& src, const std::string& dst) {
    return isDir(dst) ? fs::join(dst, fs::basename(src)) : dst;
}

// ---------------------------------------------------------------- команди

void cmdHelp(Shell& sh, const Args&);

void lsOne(Shell& sh, const Opts& o, const std::string& arg, bool header);

// ls [-l] [-S] [-r] [PATH...] — кілька операндів (маски): спершу файли, потім папки із заголовком
// ls: --color[=auto|always|never] (за замовч. auto — лише в термінал), -h — розміри людською мовою (з -l)
int lsColor = 0; // 1 — кольори (на час команди; задачі рідко кличуть ls паралельно, гірше — не той колір)

const char* lsPaint(const fs::Entry& e) {
    if (e.dir)
        return "\x1b[1;34m";
    const char* dot = strrchr(e.name.c_str(), '.');
    if (!dot)
        return nullptr;
    std::string x = dot + 1;
    for (char& c : x)
        c = char(tolower(uint8_t(c)));
    auto in = [&](std::initializer_list<const char*> l) {
        for (const char* v : l)
            if (x == v)
                return true;
        return false;
    };
    if (x == "link")
        return "\x1b[1;36m";
    if (in({"sh", "lua"}))
        return "\x1b[1;32m";
    if (in({"zip", "gz", "tar", "bin"}))
        return "\x1b[1;31m";
    if (in({"png", "jpg", "jpeg", "gif", "bmp", "mjpeg", "mjpg"}))
        return "\x1b[1;35m";
    if (in({"mp3", "wav", "mod", "mid", "midi"}))
        return "\x1b[36m";
    return nullptr;
}

std::string lsName(const fs::Entry& e, const std::string& name) {
    const char* c = lsColor ? lsPaint(e) : nullptr;
    std::string s = c ? std::string(c) + name + "\x1b[0m" : name;
    return e.dir ? s + "/" : s;
}

std::string lsSize(const Opts& o, const fs::Entry& e) {
    if (e.dir)
        return "";
    if (has(o, 'h'))
        return fs::formatSize(e.size);
    char b[24];
    snprintf(b, sizeof b, "%llu", (unsigned long long)e.size);
    return b;
}

void cmdLs(Shell& sh, const Args& args) {
    Args a;
    std::string color = "auto";
    for (const std::string& s : args) {
        const bool colour = s.rfind("--colour", 0) == 0;
        if (s == "--color" || s == "--colour")
            color = "always";
        else if (s.rfind("--color=", 0) == 0 || colour)
            color = s.substr(s.find('=') + 1);
        else if (s.size() > 2 && s[0] == '-' && s[1] == '-')
            return sh.fail("ls: unrecognized option '%s'\n", s.c_str());
        else
            a.push_back(s);
    }
    if (color != "auto" && color != "always" && color != "never")
        return sh.fail("ls: --color: auto, always or never\n");
    lsColor = color == "always" || (color == "auto" && sh.outTty());
    const Opts o = parse(a);
    if (o.rest.size() <= 1)
        return lsOne(sh, o, o.rest.empty() ? "." : o.rest[0], false);
    std::vector<std::string> dirs;
    for (const std::string& r : o.rest) {
        fs::Entry e;
        const std::string p = sh.resolve(r);
        if (isRoot(p) || (fs::stat(p, e) && e.dir))
            dirs.push_back(r);
        else if (!fs::stat(p, e))
            sh.fail("ls: %s: no such file or directory\n", r.c_str());
        else if (has(o, 'l'))
            sh.o().printf("- %10s  %s\n", lsSize(o, e).c_str(), lsName(e, r).c_str());
        else
            sh.o().printf("%s\n", lsName(e, r).c_str());
    }
    for (const std::string& d : dirs)
        lsOne(sh, o, d, true);
}

void lsOne(Shell& sh, const Opts& o, const std::string& arg, bool header) {
    const std::string p = sh.resolve(arg);
    std::vector<fs::Entry> list;
    if (isRoot(p)) {
        for (const std::string& r : fs::roots())
            if (fs::mounted(r.c_str())) {
                fs::Entry e;
                if (fs::stat(r, e))
                    list.push_back({r.substr(1), e.dir, e.size});
            }
    } else if (!fs::list(p, list)) {
        fs::Entry e;
        if (fs::stat(p, e) && e.dir)
            return sh.fail("ls: %s: permission denied\n", p.c_str());
        if (fs::stat(p, e))
            list.push_back(e);
        else
            return sh.fail("ls: %s: no such file or directory\n", p.c_str());
        list.back().name = arg; // файл — як його назвали
    }
    if (header)
        sh.o().printf("\n%s:\n", arg.c_str());
    // Як у Linux: за іменем (без регістру, папки разом з файлами); -S — за розміром (більші першими), -r — навпаки
    auto lessName = [](const fs::Entry& x, const fs::Entry& y) {
        const size_t n = std::min(x.name.size(), y.name.size());
        for (size_t i = 0; i < n; i++) {
            const int cx = tolower(uint8_t(x.name[i])), cy = tolower(uint8_t(y.name[i]));
            if (cx != cy)
                return cx < cy;
        }
        return x.name.size() < y.name.size();
    };
    if (has(o, 'S'))
        std::stable_sort(list.begin(), list.end(), [&](const fs::Entry& x, const fs::Entry& y) {
            return x.size != y.size ? x.size > y.size : lessName(x, y);
        });
    else
        std::stable_sort(list.begin(), list.end(), lessName);
    if (has(o, 'r'))
        std::reverse(list.begin(), list.end());
    for (auto& e : list) {
        if (has(o, 'l'))
            sh.o().printf("%c %10s  %s\n", e.dir ? 'd' : '-', lsSize(o, e).c_str(), lsName(e, e.name).c_str());
        else
            sh.o().printf("%s\n", lsName(e, e.name).c_str());
    }
}

void cmdCd(Shell& sh, const Args& a) {
    cmdCdImpl(sh, a); // cmd_shell.cpp: $HOME, -, OLDPWD
}

void cmdPwd(Shell& sh, const Args&) {
    sh.o().printf("%s\n", sh.cwd.c_str());
}

void cmdEcho(Shell& sh, const Args& a) {
    size_t i = 1;
    bool newline = true, esc = false;
    while (i < a.size() && a[i].size() > 1 && a[i][0] == '-' && a[i].find_first_not_of("neE", 1) == std::string::npos) {
        for (char f : a[i].substr(1)) {
            newline = newline && f != 'n';
            esc = f == 'e' ? true : f == 'E' ? false : esc;
        }
        i++;
    }
    for (; i < a.size(); i++) {
        if (esc) { // echo -e: \n \t \\ \e \c
            std::string s;
            for (size_t k = 0; k < a[i].size(); k++) {
                if (a[i][k] != '\\' || k + 1 >= a[i].size()) {
                    s += a[i][k];
                    continue;
                }
                const char c = a[i][++k];
                if (c == 'c') {
                    sh.o().print(s);
                    return;
                }
                s += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'e' ? '\x1b' : c == 'a' ? '\a' : c;
                if (!strchr("ntreac\\", c))
                    s.insert(s.size() - 1, 1, '\\');
            }
            sh.o().print(s);
        } else {
            sh.o().print(a[i]);
        }
        if (i + 1 < a.size())
            sh.o().print(" ");
    }
    if (newline)
        sh.o().print("\n");
}

void cmdTouch(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++)
        if (FILE* f = openOrComplain(sh, sh.resolve(a[i]), "ab"))
            fclose(f);
}

bool mkdirParents(const std::string& p) { // -p: разом з батьківськими, наявна папка — не помилка
    fs::Entry e;
    if (fs::stat(p, e))
        return e.dir;
    const std::string up = fs::parent(p);
    if (!up.empty() && up != p && up != "/" && !mkdirParents(up))
        return false;
    return fs::mkdir(p);
}

void cmdMkdir(Shell& sh, const Args& a) {
    const Opts o = parse(a);
    if (o.rest.empty())
        return (void)need(sh, a, 99);
    for (auto& r : o.rest)
        if (!(has(o, 'p') ? mkdirParents(sh.resolve(r)) : fs::mkdir(sh.resolve(r))))
            sh.fail("mkdir: can't create %s\n", r.c_str());
}

void cmdRm(Shell& sh, const Args& a) {
    const Opts o = parse(a);
    if (o.rest.empty())
        return (void)need(sh, a, 99);
    for (auto& r : o.rest) {
        const std::string p = sh.resolve(r);
        fs::Entry e;
        if (!fs::stat(p, e)) {
            if (!has(o, 'f')) // -f: відсутнє — не помилка
                sh.fail("rm: %s: no such file\n", r.c_str());
        } else if (e.dir && !has(o, 'r')) {
            sh.fail("rm: %s: is a directory (use -r)\n", r.c_str());
        } else if (!(fs::removeAll(p))) {
            sh.fail("rm: can't remove %s\n", r.c_str());
        }
    }
}

void cmdRmdir(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++)
        if (!isDir(sh.resolve(a[i])) || !fs::remove(sh.resolve(a[i])))
            sh.fail("rmdir: can't remove %s (not empty?)\n", a[i].c_str());
}

// Файл або папка з усім вмістом
bool copyTree(Shell& sh, const std::string& from, const std::string& to) {
    if (sh.interrupted && sh.interrupted())
        return false;
    if (!isDir(from))
        return copyFile(from, to);
    if (!isDir(to) && !fs::mkdir(to))
        return false;
    std::vector<fs::Entry> items;
    if (!fs::list(from, items))
        return false;
    bool ok = true;
    for (const fs::Entry& e : items)
        ok = copyTree(sh, fs::join(from, e.name), fs::join(to, e.name)) && ok;
    return ok;
}

// cp / mv: FROM TO або FROM... DIR
void copyOrMove(Shell& sh, const Args& a, bool move) {
    const char* me = move ? "mv" : "cp";
    const Opts o = parse(a);
    if (o.rest.size() < 2)
        return (void)need(sh, a, 99);
    const std::string dst = sh.resolve(o.rest.back());
    if (o.rest.size() > 2 && !isDir(dst)) {
        sh.fail("%s: %s: not a directory\n", me, o.rest.back().c_str());
        return;
    }
    for (size_t i = 0; i + 1 < o.rest.size(); i++) {
        const std::string from = sh.resolve(o.rest[i]), to = targetPath(from, dst);
        const std::string rf = fs::real(from), rt = fs::real(to);
        const bool dir = isDir(from);
        if (dir && !move && !has(o, 'r') && !has(o, 'R') && !has(o, 'a')) {
            sh.fail("cp: %s: is a directory (use -r)\n", o.rest[i].c_str());
        } else if (rf == rt || (dir && rt.compare(0, rf.size() + 1, rf + "/") == 0)) { // у себе — нескінченно або стерло б
            sh.fail("%s: can't %s %s into itself\n", me, move ? "move" : "copy", o.rest[i].c_str());
        } else if (move && fs::isMountPoint(from)) {
            sh.fail("mv: %s is a mount point\n", o.rest[i].c_str());
        } else if (move && fs::rename(from, to)) {
            continue;
        } else if (!copyTree(sh, from, to)) {
            sh.fail("%s: can't %s %s\n", me, move ? "move" : "copy", o.rest[i].c_str());
        } else if (move && !fs::removeAll(from)) { // rename між /flash і /sd не працює — копія + видалення
            sh.fail("mv: can't remove %s\n", o.rest[i].c_str());
        }
    }
}

void cmdMv(Shell& sh, const Args& a) {
    copyOrMove(sh, a, true);
}

void cmdCp(Shell& sh, const Args& a) {
    copyOrMove(sh, a, false);
}

// df [-h] — як у Linux: без -h у блоках по 1 КБ
void cmdDf(Shell& sh, const Args& a) {
    const bool human = has(parse(a), 'h');
    auto num = [&](uint64_t v) {
        if (human)
            return fs::formatSize(v);
        char b[24];
        snprintf(b, sizeof b, "%llu", (unsigned long long)(v / 1024));
        return std::string(b);
    };
    sh.o().printf("%-8s %10s %10s %10s %4s\n", "Mount", human ? "Size" : "1K-blocks", "Used", human ? "Free" : "Available", "Use%");
    for (const char* r : {fs::FLASH, fs::SD}) {
        fs::Info i;
        if (!fs::info(r, i))
            continue;
        sh.o().printf("%-8s %10s %10s %10s %3u%%\n", r, num(i.total).c_str(), num(i.used).c_str(), num(i.total - i.used).c_str(),
                      unsigned(i.total ? i.used * 100 / i.total : 0));
    }
}

// mount                          — що змонтовано
// mount /sd                      — змонтувати SD (вставили картку пізніше)
// mount [--bind] [-r] [-o bind,ro] SRC DST — bind: папка чи файл з /flash або /sd -> будь-який шлях (у /etc/fstab)
void cmdMount(Shell& sh, const Args& a) {
    if (a.size() == 1) {
        if (fs::mounted(fs::FLASH))
            sh.o().printf("flash on /flash type littlefs (rw)\n");
        if (fs::mounted(fs::SD))
            sh.o().printf("sd on /sd type vfat (rw)\n");
        for (const fs::Mount& m : fs::mounts())
            sh.o().printf("%s on %s type bind (%s)%s\n", m.source.c_str(), m.target.c_str(), m.readOnly ? "ro" : "rw",
                          fs::mounted(m.target.c_str()) ? "" : " unavailable");
        return;
    }
    if (!needRoot(sh))
        return;
    bool ro = false;
    Args pos;
    for (size_t i = 1; i < a.size(); i++) {
        const std::string& x = a[i];
        if (x == "--bind" || x == "-B" || x == "--rbind")
            continue;
        if (x == "-r" || x == "--read-only") {
            ro = true;
        } else if (x == "-w" || x == "--rw") {
            ro = false;
        } else if (x == "-o" && i + 1 < a.size()) {
            const std::string o = "," + a[++i] + ",";
            if (o.find(",ro,") != std::string::npos)
                ro = true;
            if (o.find(",rw,") != std::string::npos)
                ro = false;
        } else if (!x.empty() && x[0] == '-') {
            return sh.fail("mount: unknown option %s\n", x.c_str());
        } else {
            pos.push_back(x);
        }
    }
    if (pos.size() == 1 && sh.resolve(pos[0]) == fs::SD) {
        if (!fs::mountSd())
            sh.o().printf("mount: no SD card\n");
        return;
    }
    if (pos.size() != 2)
        return sh.fail("usage: mount | mount /sd | mount [--bind] [-r|-o ro] SRC DST\n");
    std::string err;
    if (!fs::bind(sh.resolve(pos[0]), sh.resolve(pos[1]), ro, &err))
        sh.o().printf("mount: %s\n", err.c_str());
}

// umount /sd | umount DST (прибрати bind; /home повертається на /sd/home)
void cmdUmount(Shell& sh, const Args& a) {
    if (!need(sh, a, 1) || !needRoot(sh))
        return;
    const std::string p = sh.resolve(a[1]);
    if (p == fs::SD) {
        if (fs::volumeOf(sh.cwd) == fs::SD) // cwd на картці (зокрема /home на SD)
            sh.cwd = "/";
        fs::unmountSd();
    } else if (p == fs::ETC) {
        sh.o().printf("umount: /etc: built in (/sd/etc, without SD /flash/etc)\n");
    } else if (p == fs::VAR) {
        sh.o().printf("umount: /var: built in (/sd/var, without SD /flash/var)\n");
    } else if (p == fs::USR) {
        sh.o().printf("umount: /usr: built in (/sd/usr, without SD /flash/usr)\n");
    } else if (p == fs::TMP) {
        sh.o().printf("umount: /tmp: built in (/sd/tmp, without SD /flash/tmp; cleared at boot)\n");
    } else if (fs::isMountPoint(p)) {
        if (sh.cwd == p || sh.cwd.compare(0, p.size() + 1, p + "/") == 0)
            sh.cwd = "/";
        if (!fs::unbind(p))
            sh.fail("umount: %s: can't write /etc/fstab\n", a[1].c_str());
    } else {
        sh.fail("umount: %s: not mounted\n", a[1].c_str());
    }
}

#if NILKA_LITE
// Перевірка екранів без Lua (його стан сам забирає 28-41 КБ); дія — за 1,5 с, коли команда вже віддала пам'ять
void cmdUiTest(Shell& sh, const Args& a) {
    const std::string what = a.size() > 1 ? a[1] : "", arg = a.size() > 2 ? a[2] : "";
    if (what == "text")
        return sh.o().print(ui::screenText());
    if (what == "play") { // u d a b — клавіші, l r t — тримати ← → ↑ до наступного кроку (2 с), . — чекати; перед кожною — пам'ять і написи в журнал (консоль можна закрити: exit)
        ui::post([keys = arg, script = a.size() > 3 ? a[3] : std::string()] { // SCRIPT — запустити перед першою клавішею
            static std::string first;
            first = script;
            lv_timer_create([](lv_timer_t* t) {
                auto* left = static_cast<std::string*>(lv_timer_get_user_data(t));
                if (!first.empty()) {
                    if (first.compare(0, 5, "open:") == 0)
                        uiopen::open(first.substr(5), "");
                    else
                        LuaRunnerApp::launch(first);
                    first.clear();
                    return;
                }
                const nilka::sys::Heap h = nilka::sys::heapInternal();
                std::string s;
                const std::string all = ui::screenText(); // без istringstream: сам він — 150 КБ прошивки (locale)
                for (size_t at = 0, end; at < all.size(); at = end + 1) { // "x y w h вибраний ТЕКСТ"
                    end = std::min(all.find('\n', at), all.size());
                    const std::string l = all.substr(at, end - at);
                    size_t p = 0;
                    for (int i = 0; i < 5 && p != std::string::npos; i++)
                        p = l.find(' ', p ? p + 1 : 0);
                    if (p != std::string::npos && l.size() > p + 4)
                        s += (l[p - 1] == '1' ? " >" : " ") + l.substr(p + 1);
                }
                const char c = left->empty() ? 0 : (*left)[0];
                nilka::os::log("[uitest] RAM %u KB, block %u KB:%s | %c\n", unsigned(h.free / 1024), unsigned(h.largest / 1024),
                               s.substr(0, 150).c_str(), c ? c : '-');
                if (!c) {
                    delete left;
                    lv_timer_delete(t);
                    return;
                }
                left->erase(0, 1);
                nilka::kbd::report(0, nullptr, 0);
                if (c == '.')
                    return;
                if (c == 'l' || c == 'r' || c == 't') {
                    const uint8_t code = c == 'l' ? nilka::kbd::Left : c == 'r' ? nilka::kbd::Right : nilka::kbd::Up;
                    nilka::kbd::report(0, &code, 1);
                    return;
                }
                if (c == '@') { // @ТЕКСТ@ — набрати клавіатурою (латиниця, цифри): ~ — Enter, # — Tab, % — Esc, ^ — Backspace, _ — пробіл
                    const size_t end = left->find('@');
                    for (const char k : left->substr(0, end)) {
                        static const char PLAIN[] = "abcdefghijklmnopqrstuvwxyz1234567890~%^#_-=[]\\\0;'`,./";
                        const char* q = static_cast<const char*>(memchr(PLAIN, k, sizeof(PLAIN) - 1));
                        if (!q)
                            continue;
                        const uint8_t code = uint8_t(q - PLAIN + 4);
                        nilka::kbd::report(0, &code, 1);
                        nilka::kbd::report(0, nullptr, 0);
                    }
                    left->erase(0, end == std::string::npos ? end : end + 1);
                    return;
                }
                nilka::Event e = {};
                e.key = c == 'u' ? nilka::Key::Up : c == 'd' ? nilka::Key::Down : c == 'a' ? nilka::Key::A : nilka::Key::B;
                e.type = nilka::EventType::KeyDown;
                nilka::input.inject(e);
                e.type = nilka::EventType::KeyUp;
                nilka::input.inject(e);
            }, 2000, new std::string(keys));
        });
        return;
    }
    auto* run = new std::function<void()>([what, arg] {
        if (what == "open") {
            uiopen::open(arg, "");
        } else if (what == "launch") {
            LuaRunnerApp::launch(arg);
        } else {
            nilka::Event e = {};
            e.key = arg == "up" ? nilka::Key::Up : arg == "down" ? nilka::Key::Down : arg == "a" ? nilka::Key::A : nilka::Key::B;
            e.type = nilka::EventType::KeyDown;
            nilka::input.inject(e);
            e.type = nilka::EventType::KeyUp;
            nilka::input.inject(e);
        }
    });
    if (what != "key") // застосунок міг забрати все — на `free` стеку вже нема: пам'ять і екран — у журнал, потім закрити
        ui::post([arg] {
            static std::string name;
            name = arg;
            lv_timer_t* t = lv_timer_create([](lv_timer_t* t) {
                static int step = 0;
                if (step++ == 0) {
                    const nilka::sys::Heap h = nilka::sys::heapInternal();
                    std::string s = ui::screenText();
                    std::replace(s.begin(), s.end(), '\n', '|');
                    nilka::os::log("[uitest] %s: RAM %u KB, block %u KB; %s\n", name.c_str(), unsigned(h.free / 1024),
                                   unsigned(h.largest / 1024), s.substr(0, 160).c_str());
                    return;
                }
                step = 0;
                nilka::Event e = {};
                e.key = nilka::Key::B;
                e.type = nilka::EventType::KeyDown;
                nilka::input.inject(e);
                e.type = nilka::EventType::KeyUp;
                nilka::input.inject(e);
                lv_timer_delete(t);
            }, 5000, nullptr);
            (void)t;
        });
    ui::post([run] {
        lv_timer_t* t = lv_timer_create([](lv_timer_t* t) {
            std::unique_ptr<std::function<void()>> f(static_cast<std::function<void()>*>(lv_timer_get_user_data(t)));
            (*f)();
        }, 1500, run);
        lv_timer_set_repeat_count(t, 1);
    });
}
#endif

void cmdFree(Shell& sh, const Args&) {
    // min — найменше вільне з моменту старту, block — найбільший суцільний шматок
    auto row = [&sh](const char* name, const nilka::sys::Heap& h) {
        sh.o().printf("%-6s %9s %9s %9s %9s\n", name, fs::formatSize(h.total).c_str(), fs::formatSize(h.free).c_str(),
                      fs::formatSize(h.minFree).c_str(), fs::formatSize(h.largest).c_str());
    };
    sh.o().printf("%-6s %9s %9s %9s %9s\n", "", "total", "free", "min", "block");
    row("RAM", nilka::sys::heapInternal());
    const nilka::sys::Heap ps = nilka::sys::heapPsram();
    if (ps.total)
        row("PSRAM", ps);
}

// Таски: стек (розмір / найбільше використано / де), ядро, пріоритет. Сума стеків у внутрішній RAM — внизу.
// mkfs /sd — форматувати картку (FAT), без питань, як у Linux
void cmdMkfs(Shell& sh, const Args& a) {
    if (a.size() != 2 || sh.resolve(a[1]) != fs::SD)
        return sh.fail("usage: mkfs /sd  (erases the SD card)\n");
    if (!needRoot(sh))
        return;
    if (fs::volumeOf(sh.cwd) == fs::SD)
        sh.cwd = "/";
    if (fs::formatSd())
        sh.o().print("done\n");
    else
        sh.fail("mkfs: failed\n");
}

void cmdUptime(Shell& sh, const Args&) {
    const uint32_t s = nilka::os::millis() / 1000;
    sh.o().printf("up %u days, %02u:%02u:%02u\n", unsigned(s / 86400), unsigned(s / 3600 % 24), unsigned(s / 60 % 60), unsigned(s % 60));
}

// uname [-a|-s|-n|-r|-v|-m]: ім'я ОС, вузол (плата), версія (дата.номер збірки), збірка, апаратура (чип)
void cmdUname(Shell& sh, const Args& a) {
    const nilka::sys::Info i = nilka::sys::info();
    std::string flags = a.size() > 1 && a[1].size() > 1 && a[1][0] == '-' ? a[1].substr(1) : "s";
    if (flags.find('a') != std::string::npos)
        flags = "snrvm";
    std::string out;
    auto add = [&out](const std::string& v) {
        if (!out.empty())
            out += ' ';
        out += v;
    };
    for (char f : flags) {
        if (f == 's')
            add(NILKA_OS_NAME);
        else if (f == 'n')
            add(i.board);
        else if (f == 'r')
            add(nilkaVersion());
        else if (f == 'v')
            add(std::string("LVGL ") + std::to_string(LVGL_VERSION_MAJOR) + "." + std::to_string(LVGL_VERSION_MINOR) + "." +
                std::to_string(LVGL_VERSION_PATCH) + " " + nilkaCompiler());
        else if (f == 'm')
            add(i.chip);
        else {
            sh.fail("uname: unknown option -%c\n", f);
            return;
        }
    }
    sh.o().printf("%s\n", out.c_str());
}

// SD-картка як USB-флешка (як Files -> USB drive): COM-порт і /sd зникнуть; «витягти» на ПК — перезапуск
void cmdUsbdrive(Shell& sh, const Args&) {
    if (!needRoot(sh))
        return;
    if (!nilka::usbdrive::available()) {
        sh.o().printf("usbdrive: no SD card\n");
        return;
    }
    sh.o().printf("SD card -> USB drive. This console and /sd go away;\n"
                  "eject the drive on the PC and the device restarts.\n");
    nilka::os::sleepMs(300); // дати виводу дійти до ПК
#if NILKA_HAS_DISPLAY // без екрана SD-картки немає (available() false)
    ui::post([] {
        ui::AppManager::open(new UsbDriveApp());
    });
#endif
}

void cmdSleep(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    const uint32_t ms = uint32_t(atof(a[1].c_str()) * 1000), t0 = nilka::os::millis();
    while (nilka::os::millis() - t0 < ms) { // ^C — перервати
        if (sh.interrupted && sh.interrupted()) {
            sh.status = 130;
            return;
        }
        const uint32_t left = ms - (nilka::os::millis() - t0);
        nilka::os::sleepMs(left < 50 ? left : 50);
    }
}

void cmdClear(Shell& sh, const Args&) {
    sh.o().print("\x1b[2J\x1b[H");
}

// Вбудована, а не Lua: на платі без PSRAM для знімка застосунку на весь екран не лишається пам'яті на стан Lua
void cmdScreenshot(Shell& sh, const Args& a) {
    if (a.size() > 2)
        return sh.fail("usage: screenshot [FILE.png]\n");
    std::string err;
    const std::string p = ui::screenshot(a.size() > 1 ? sh.resolve(a[1]) : "", &err);
    if (p.empty()) {
        sh.fail("screenshot: %s\n", err.c_str());
        return;
    }
    sh.o().printf("%s\n", p.c_str());
}

void cmdReboot(Shell& sh, const Args&) {
    if (!needRoot(sh))
        return;
    sh.o().print("rebooting...\n");
    nilka::os::sleepMs(200);
    nilka::sys::reboot();
}

// lua            — REPL (exit — вийти)
// lua -e CODE    — виконати рядок
// lua FILE [ARG...]
void cmdLua(Shell& sh, const Args& args) {
    std::string* const tail = std::exchange(sh.tail, nullptr);
    // "--shell-cwd" (ставить оболонка для команд з PATH): поточна папка — оболонки, не скрипта
    const bool shellCwd = args.size() > 2 && args[1] == "--shell-cwd";
    Args a = args;
    if (shellCwd)
        a.erase(a.begin() + 1);
    // --screen: показувати на екрані пристрою (полотно, діалоги) — лише root; інакше діалоги — текстом тут
    bool onScreen = false;
    if (a.size() > 1 && a[1] == "--screen") {
        if (nilka::os::uid() != 0)
            return sh.fail("lua: --screen: root only\n");
        onScreen = true;
        a.erase(a.begin() + 1);
    }
    // --trust: свій скрипт без обмежень (дозволи, system/perm); із застосунку не діє — його мітка успадкована
    const bool trust = a.size() > 1 && a[1] == "--trust";
    if (trust)
        a.erase(a.begin() + 1);
    struct Vm {
        luart::Context ctx;
        lua_State* L = nullptr;
        ~Vm() {
            luart::close(L);
        }
    };
    auto vm = std::make_shared<Vm>();
    vm->ctx.out = &sh.o();
    vm->ctx.err = &sh.err();
    vm->ctx.cwd = sh.cwd;
    vm->ctx.env = sh.env;
    vm->ctx.aborted = sh.interrupted;
    if (sh.in) {
        // stdin з конвеєра: io.read читає його; кінець — як ^D
        vm->ctx.termEcho = false;
        auto data = std::make_shared<std::pair<std::string, size_t>>(*sh.in, 0);
        vm->ctx.pipeIn = data;
        vm->ctx.readByte = [data](int) {
            if (data->second >= data->first.size())
                return 4;
            const char c = data->first[data->second++];
            return c == '\n' ? int('\r') : int(uint8_t(c));
        };
    } else if (sh.interactive()) {
        Shell* s = &sh;
        vm->ctx.readByte = [s](int timeoutMs) {
            return s->readByte(timeoutMs);
        };
    }
    vm->ctx.outTty = sh.outTty();
    vm->ctx.screen = onScreen;
    vm->ctx.trusted = trust;
    vm->ctx.userArgs = true;
    if (onScreen)
        vm->ctx.keepAwake = std::make_shared<ui::KeepAwake>();
    if (memguard::enough(memguard::Kind::Command, a.size() > 1 ? a[1] : "lua"))
        vm->L = luart::open(&vm->ctx);
    if (!vm->L)
        return sh.fail("lua: out of memory\n");
    {
        std::string cmd;
        for (const std::string& w : a)
            cmd += (cmd.empty() ? "" : " ") + w;
        procs::rename(vm->ctx.pid, cmd.size() > 60 ? cmd.substr(0, 57) + "..." : cmd);
    }

    if (a.size() == 1) {
        sh.o().print("Lua 5.4 on nilka. 'exit' to leave, ^C interrupts.\n");
        sh.modePrompt = "> ";
        sh.mode = [vm](const std::string& line) {
            if (line == "exit" || line == "quit")
                return false;
            luart::replLine(vm->L, line);
            return true;
        };
        return;
    }
    bool ok = true;
    if (a[1] == "-e") {
        ok = a.size() < 3 || luart::runString(vm->L, a[2]);
    } else {
        const std::string path = sh.resolve(a[1]);
        if (!shellCwd)
            vm->ctx.cwd = nilka::fs::parent(path);
        vm->ctx.canExec = true;
        ok = luart::runFile(vm->L, path, Args(a.begin() + 2, a.end()));
    }
    // $?: os.exit(code); помилка Lua — 1; інакше 0 (запис у io.stderr код не змінює)
    sh.status = vm->ctx.exited ? vm->ctx.exitCode : ok ? 0 : 1;
    if (vm->ctx.exited && !vm->ctx.next.empty()) { // os.exec
        const std::string next = std::move(vm->ctx.next);
        vm.reset();
        if (tail)
            *tail = next;
        else
            sh.runSub(next);
    }
}

void runScriptCmd(Shell& sh, const Args& a, bool subshell) {
    if (!need(sh, a, 1))
        return;
    const std::string path = sh.resolve(a[1]);
    if (!sh.runScript(path, Args(a.begin() + 1, a.end()), subshell)) // $0 — ім'я скрипта
        sh.fail("%s: can't open %s\n", a[0].c_str(), path.c_str());
}

void cmdSh(Shell& sh, const Args& a) {
    if (a.size() > 2 && a[1] == "-c") // sh -c 'CMD' [NAME [ARG...]]
        return sh.runText(a[2], a.size() > 3 ? Args(a.begin() + 3, a.end()) : Args{"sh"}, true);
    runScriptCmd(sh, a, true);
}

void cmdSource(Shell& sh, const Args& a) {
    runScriptCmd(sh, a, false);
}

// ---------------------------------------------------------------- користувачі

// Виконати рядок від імені uid і повернути попереднього (su -c, sudo CMD)
void runAs(Shell& sh, int uid, const std::string& line) {
    const int prev = sh.uid;
    const auto env = sh.env;
    sh.become(uid);
    sh.runLine(line);
    sh.uid = prev;
    nilka::os::setUid(prev);
    sh.env = env;
}

// Перейти до користувача до exit (su, sudo -s)
void pushUser(Shell& sh, int uid, bool login) {
    sh.suStack.push_back({sh.uid, sh.env});
    sh.become(uid);
    if (login) // su - : як новий вхід — домашня папка
        sh.cwd = sh.getenv("HOME").empty() ? "/" : sh.getenv("HOME");
}

// Застосунок (мітка os::appTag) прав не підвищує: лише ui.require_admin — з питанням на екрані
bool notFromApp(Shell& sh, const char* cmd) {
    if (!perm::restricted())
        return true;
    nilka::os::log("[%s] refused for app %s\n", cmd, perm::id(nilka::os::appTag()).c_str());
    sh.fail("%s: not allowed for apps (use ui.require_admin)\n", cmd);
    return false;
}

bool authenticate(Shell& sh, const std::string& user, const char* prompt) {
    std::string pass;
    if (!sh.readPassword(prompt, pass))
        return false;
    if (users::check(user, pass))
        return true;
    nilka::os::sleepMs(1000);
    return false;
}

void cmdSu(Shell& sh, const Args& a) {
    if (!notFromApp(sh, "su"))
        return;
    std::string user = "root", cmd;
    bool login = false;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i] == "-" || a[i] == "-l" || a[i] == "--login")
            login = true;
        else if (a[i] == "-c" && i + 1 < a.size())
            cmd = a[++i];
        else if (a[i][0] == '-')
            return sh.fail("usage: su [-] [USER] [-c CMD]\n");
        else
            user = a[i];
    }
    users::User u;
    if (!users::find(user, u))
        return sh.fail("su: user %s does not exist\n", user.c_str());
    if (sh.uid != users::ROOT_UID && !authenticate(sh, user, "Password: "))
        return sh.fail("su: Authentication failure\n");
    nilka::os::log("[su] %s -> %s\n", users::nameOf(sh.uid).c_str(), user.c_str());
    if (!cmd.empty())
        return runAs(sh, u.uid, cmd);
    pushUser(sh, u.uid, login);
}

void cmdSudo(Shell& sh, const Args& a) {
    if (!notFromApp(sh, "sudo"))
        return;
    std::string user = "root";
    bool shellMode = false;
    size_t i = 1;
    for (; i < a.size() && a[i][0] == '-'; i++) {
        if (a[i] == "-u" && i + 1 < a.size()) {
            user = a[++i];
        } else if (a[i] == "-s" || a[i] == "-i") {
            shellMode = true;
        } else if (a[i] == "-k") {
            sh.sudoUntil = 0;
            if (i + 1 == a.size())
                return;
        } else if (a[i] == "--") {
            i++;
            break;
        } else {
            return sh.fail("usage: sudo [-u USER] CMD... | sudo -s | sudo -k\n");
        }
    }
    if (!shellMode && i >= a.size())
        return sh.fail("usage: sudo [-u USER] CMD... | sudo -s | sudo -k\n");
    users::User u;
    if (!users::find(user, u))
        return sh.fail("sudo: unknown user %s\n", user.c_str());
    const std::string me = users::nameOf(sh.uid);
    if (sh.uid != users::ROOT_UID) {
        if (!users::canSudo(me)) {
            nilka::os::log("[sudo] %s is not in group sudo\n", me.c_str());
            return sh.fail("sudo: %s is not in the sudoers file (group sudo, /etc/sudoers)\n", me.c_str());
        }
        if (!users::sudoNoPassword(me) && (!sh.sudoUntil || int32_t(nilka::os::millis() - sh.sudoUntil) >= 0)) {
            const std::string prompt = "[sudo] password for " + me + ": ";
            bool ok = false;
            for (int t = 0; t < 3 && !ok; t++) {
                ok = authenticate(sh, me, prompt.c_str());
                if (!ok && !sh.interactive())
                    break;
                if (!ok && t < 2)
                    sh.term().print("Sorry, try again.\n");
            }
            if (!ok)
                return sh.fail("sudo: authentication failure\n");
        }
        sh.sudoUntil = nilka::os::millis() + 5 * 60 * 1000;
        if (!sh.sudoUntil)
            sh.sudoUntil = 1;
    }
    if (shellMode) {
        nilka::os::log("[sudo] %s: shell as %s\n", me.c_str(), user.c_str());
        return pushUser(sh, u.uid, false);
    }
    std::string line;
    for (size_t k = i; k < a.size(); k++)
        line += (k > i ? " " : "") + quoteArg(a[k]);
    nilka::os::log("[sudo] %s: %s\n", me.c_str(), line.c_str());
    runAs(sh, u.uid, line);
}

void cmdExit(Shell& sh, const Args& a) {
    sh.quit = true;
    if (a.size() > 1)
        sh.status = atoi(a[1].c_str());
    else
        sh.status = sh.prevStatus;
}

// exec CMD [ARG...] — виконати замість оболонки: після команди — вихід
void cmdExec(Shell& sh, const Args& a) {
    if (a.size() < 2)
        return;
    std::string line;
    for (size_t i = 1; i < a.size(); i++)
        line += (i > 1 ? " " : "") + quoteArg(a[i]);
    sh.runLine(line);
    sh.quit = true;
}

// chmod, chown, umask: прав доступу й власників у наших ФС немає — лише для сумісності зі скриптами (ssh-copy-id)
void cmdChmod(Shell& sh, const Args& a) {
    Args w; // -R — де завгодно (chown U:G DIR -R)
    for (size_t i = 1; i < a.size(); i++)
        if (a[i] != "-R")
            w.push_back(a[i]);
    if (w.size() < 2)
        return sh.fail("usage: %s [-R] %s FILE...\n", a[0].c_str(), a[0] == "chown" ? "OWNER[:GROUP]" : "MODE");
    for (size_t i = 1; i < w.size(); i++) {
        fs::Entry e;
        if (!fs::stat(sh.resolve(w[i]), e))
            sh.fail("%s: %s: no such file or directory\n", a[0].c_str(), w[i].c_str());
    }
}

void cmdUmask(Shell& sh, const Args& a) {
    if (a.size() < 2)
        sh.o().print("0022\n");
}

// export [NAME=VALUE | NAME]... — без аргументів: список (як env)
void cmdEnv(Shell& sh, const Args& a) {
    if (a.size() < 2 || a[0] == "env") {
        for (const auto& kv : sh.env)
            sh.o().printf("%s=%s\n", kv.first.c_str(), kv.second.c_str());
        sh.o().printf("PWD=%s\n", sh.cwd.c_str());
        return;
    }
    for (size_t i = 1; i < a.size(); i++) {
        const size_t eq = a[i].find('=');
        if (eq == std::string::npos) {
            sh.env.emplace(a[i], ""); // export NAME — лише оголосити
        } else if (eq > 0) {
            sh.env[a[i].substr(0, eq)] = a[i].substr(eq + 1);
        }
    }
}

// history [N] — команди з файлу історії (нумеровані); history -c — очистити файл
void cmdHistory(Shell& sh, const Args& a) {
    const std::string f = sh.historyFile();
    if (f.empty())
        return sh.fail("history: HISTFILE is empty (history is not saved)\n");
    if (a.size() > 1 && a[1] == "-c") {
        nilka::fs::remove(f);
        return;
    }
    const long want = a.size() > 1 ? atol(a[1].c_str()) : 0;
    std::vector<std::string> lines;
    if (FILE* fp = nilka::fs::open(f, "r")) {
        char buf[300];
        while (fgets(buf, sizeof(buf), fp)) {
            size_t n = strlen(buf);
            while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
                buf[--n] = 0;
            if (n)
                lines.emplace_back(buf);
        }
        fclose(fp);
    }
    const size_t from = want > 0 && size_t(want) < lines.size() ? lines.size() - size_t(want) : 0;
    for (size_t i = from; i < lines.size(); i++)
        sh.o().printf("%5u  %s\n", unsigned(i + 1), lines[i].c_str());
}

void cmdUnset(Shell& sh, const Args& a) {
    for (size_t i = 1; i < a.size(); i++)
        sh.env.erase(a[i]);
}

void cmdWhich(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++) {
        if (findCommand(a[i])) {
            sh.o().printf("%s: shell built-in\n", a[i].c_str());
            continue;
        }
        const std::string p = sh.which(a[i]);
        if (p.empty())
            sh.fail("%s: not found\n", a[i].c_str());
        else
            sh.o().printf("%s\n", p.c_str());
    }
}

// dmesg [-c] [-p]: лог поточного запуску (-c — потім очистити), -p — хвіст попереднього (до скидання)
void cmdDmesg(Shell& sh, const Args& a) {
    bool clear = false, prev = false, follow = false;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i] == "-c")
            clear = true;
        else if (a[i] == "-p")
            prev = true;
        else if (a[i] == "-w")
            follow = true;
        else if (a[i] == "-D" || a[i] == "-E") { // лог у консоль (Serial): вимкнути / увімкнути
            if (needRoot(sh))
                nilka::syslog::setConsole(a[i] == "-E");
            return;
        } else {
            sh.fail("usage: dmesg [-c] [-p] [-w] [-D|-E]\n");
            return;
        }
    }
    if (follow) { // як tail -f: нове — по мірі появи, ^C — вийти
        uint64_t pos = 0;
        while (!(sh.interrupted && sh.interrupted())) {
            std::string chunk;
            nilka::syslog::readFrom(pos, chunk);
            if (!chunk.empty())
                sh.o().print(chunk);
            nilka::os::sleepMs(200);
        }
        return;
    }
    if (prev) {
        const std::string p = nilka::syslog::previousBoot();
        if (p.empty())
            sh.o().print("dmesg: no log from the previous run (power-on start)\n");
        else
            sh.o().print(p);
        return;
    }
    sh.o().print(nilka::syslog::read());
    if (clear)
        nilka::syslog::clear();
}

const Command COMMANDS[] = {
    {"help", "help", cmdHelp},
    {"busybox", "busybox", cmdHelp},
    {"ls", "ls [-lhSr] [--color[=WHEN]] [path]", cmdLs},
    {"cd", "cd [DIR | -]  (no DIR — $HOME)", cmdCd},
    {"pwd", "pwd", cmdPwd},
    {"echo", "echo [-n] [-e] TEXT... [> FILE]", cmdEcho},
    {"touch", "touch FILE...", cmdTouch},
    {"chmod", "chmod MODE FILE...  (no effect: the file systems keep no permissions)", cmdChmod},
    {"chown", "chown [-R] OWNER[:GROUP] FILE...  (no effect: the file systems keep no owners)", cmdChmod},
    {"umask", "umask [MODE]  (no effect)", cmdUmask},
    {"exec", "exec CMD [ARG...]  (run and exit the shell)", cmdExec},
    {"mkdir", "mkdir [-p] DIR...", cmdMkdir},
    {"rm", "rm [-r] PATH...", cmdRm},
    {"rmdir", "rmdir DIR...", cmdRmdir},
    {"mv", "mv FROM TO | mv FROM... DIR", cmdMv},
    {"cp", "cp [-r] FROM TO | cp [-r] FROM... DIR", cmdCp},
    {"df", "df [-h]", cmdDf},
    {"mount", "mount [/sd | [--bind] [-r] SRC DST]", cmdMount},
    {"umount", "umount /sd | DST", cmdUmount},
#if NILKA_LITE
    {"uitest", "uitest open NAME|launch PATH|key up|down|a|b|play KEYS [SCRIPT]|text", cmdUiTest},
#endif
    {"free", "free", cmdFree},
    {"uptime", "uptime", cmdUptime},
    {"mkfs", "mkfs /sd", cmdMkfs},
    {"uname", "uname [-a|-s|-n|-r|-v|-m]", cmdUname},
    {"usbdrive", "usbdrive  (SD card as a USB drive until ejected)", cmdUsbdrive},
    {"sleep", "sleep SECONDS", cmdSleep},
    {"clear", "clear", cmdClear},
    {"reboot", "reboot", cmdReboot},
    {"screenshot", "screenshot [FILE.png]  (default: ~/screenshots)", cmdScreenshot},
    {"lua", "lua [--screen] [--trust] [-e CODE | FILE [ARG...]]", cmdLua},
    {"sh", "sh FILE [ARG...] | sh -c CMD [NAME [ARG...]]  (or ./FILE.sh)", cmdSh},
    {"source", "source FILE [ARG...]  (or . FILE)", cmdSource},
    {".", ". FILE [ARG...]", cmdSource},
    {"dmesg", "dmesg [-c] [-p] [-w] [-D|-E]  (system log; -p before the last reset, -w follow, -E/-D to console on/off; files: /var/log)", cmdDmesg},
    {"env", "env", cmdEnv},
    {"export", "export [NAME=VALUE]...  (also NAME=VALUE; use $NAME / ${NAME})", cmdEnv},
    {"unset", "unset NAME...", cmdUnset},
    {"history", "history [N] | history -c  (saved in $HISTFILE, default $HOME/.sh_history)", cmdHistory},
    {"which", "which NAME...  (PATH: NAME, NAME.sh, NAME.lua)", cmdWhich},
    {"su", "su [-] [USER] [-c CMD]  (default root; exit — back)", cmdSu},
    {"sudo", "sudo [-u USER] CMD... | sudo -s | sudo -k  (group sudo; your password, remembered 5 min)", cmdSudo},
    {"exit", "exit", cmdExit},
    {"logout", "logout", cmdExit},
};

void cmdHelp(Shell& sh, const Args&) {
    sh.o().print("Commands (paths: /home /sd /flash /etc /tmp /var /proc; a | b, a; b, a && b, a || b, a &;\n"
                 "  redirect: > >> < 2> 2>&1; variables: $NAME $?):\n");
    size_t n;
    const Command* all = commands(n);
    for (size_t i = 0; i < n; i++)
        sh.o().printf("  %s\n", all[i].usage);
    // Програми з PATH (Lua/sh: системні в /rom/bin, пакети в /usr/bin, свої в ~/bin): лише імена, довідка — NAME --help
    const std::string path = sh.getenv("PATH");
    std::vector<std::string> seen;
    size_t from = 0;
    while (from <= path.size()) {
        size_t c = path.find(':', from);
        if (c == std::string::npos)
            c = path.size();
        const std::string dir = path.substr(from, c - from);
        from = c + 1;
        if (dir.empty())
            continue;
        std::vector<fs::Entry> list;
        if (!fs::list(sh.resolve(dir), list))
            continue;
        std::string line;
        for (const fs::Entry& e : list) {
            if (e.dir)
                continue;
            std::string name = e.name;
            for (const char* ext : {".lua", ".sh"})
                if (name.size() > strlen(ext) && name.compare(name.size() - strlen(ext), std::string::npos, ext) == 0)
                    name.resize(name.size() - strlen(ext));
            if (std::find(seen.begin(), seen.end(), name) != seen.end())
                continue;
            seen.push_back(name);
            line += (line.empty() ? "" : " ") + name;
        }
        if (line.empty())
            continue;
        sh.o().printf("Programs in %s (NAME --help):\n", dir.c_str());
        size_t col = 0;
        std::string word;
        for (size_t i = 0; i <= line.size(); i++) { // переносимо за ~76 символів
            if (i < line.size() && line[i] != ' ') {
                word += line[i];
                continue;
            }
            if (col + word.size() + 1 > 76) {
                sh.o().print("\n");
                col = 0;
            }
            sh.o().printf("%s%s", col ? " " : "  ", word.c_str());
            col += word.size() + (col ? 1 : 2);
            word.clear();
        }
        sh.o().print("\n");
    }
}

} // namespace

const char* openError(const std::string& path, const char* mode) {
    if (!nilka::fs::writable(path, mode))
        return "permission denied";
    nilka::fs::Entry e;
    if (!nilka::fs::stat(path, e))
        return "no such file";
    return e.dir ? "is a directory" : "can't open";
}

bool needRoot(Shell& sh) {
    if (users::isRoot())
        return true;
    sh.fail("%s: permission denied (need root; try sudo)\n", sh.cmdName.c_str());
    return false;
}

extern const Command TEXT_COMMANDS[];
extern const size_t TEXT_COMMANDS_COUNT;
extern const Command PROC_COMMANDS[];
extern const size_t PROC_COMMANDS_COUNT;
extern const Command NET_COMMANDS[];
extern const size_t NET_COMMANDS_COUNT;
extern const Command MORE_COMMANDS[];
extern const size_t MORE_COMMANDS_COUNT;
extern const Command ZIP_COMMANDS[];
extern const size_t ZIP_COMMANDS_COUNT;
extern const Command TAR_COMMANDS[];
extern const size_t TAR_COMMANDS_COUNT;
extern const Command SCREEN_COMMANDS[];
extern const size_t SCREEN_COMMANDS_COUNT;
extern const Command SSH_COMMANDS[];
extern const size_t SSH_COMMANDS_COUNT;
extern const Command SHELL_COMMANDS[];
extern const size_t SHELL_COMMANDS_COUNT;

const Command* commands(size_t& count) {
    static std::vector<Command> all = [] {
        std::vector<Command> v(COMMANDS, COMMANDS + sizeof(COMMANDS) / sizeof(COMMANDS[0]));
        v.insert(v.begin() + 2, TEXT_COMMANDS, TEXT_COMMANDS + TEXT_COMMANDS_COUNT);
        v.insert(v.begin() + 2 + long(TEXT_COMMANDS_COUNT), MORE_COMMANDS, MORE_COMMANDS + MORE_COMMANDS_COUNT);
        v.insert(v.begin() + 2 + long(TEXT_COMMANDS_COUNT + MORE_COMMANDS_COUNT), ZIP_COMMANDS,
                 ZIP_COMMANDS + ZIP_COMMANDS_COUNT);
        v.insert(v.begin() + 2 + long(TEXT_COMMANDS_COUNT + MORE_COMMANDS_COUNT + ZIP_COMMANDS_COUNT), TAR_COMMANDS,
                 TAR_COMMANDS + TAR_COMMANDS_COUNT);
        v.insert(v.end() - 2, PROC_COMMANDS, PROC_COMMANDS + PROC_COMMANDS_COUNT); // перед exit/logout
        v.insert(v.end() - 2, SCREEN_COMMANDS, SCREEN_COMMANDS + SCREEN_COMMANDS_COUNT);
        v.insert(v.end() - 2, NET_COMMANDS, NET_COMMANDS + NET_COMMANDS_COUNT);
        v.insert(v.end() - 2, SSH_COMMANDS, SSH_COMMANDS + SSH_COMMANDS_COUNT);
        v.insert(v.end() - 2, SHELL_COMMANDS, SHELL_COMMANDS + SHELL_COMMANDS_COUNT);
        return v;
    }();
    count = all.size();
    return all.data();
}

const Command* findCommand(const std::string& name) {
    size_t n;
    const Command* all = commands(n);
    for (size_t i = 0; i < n; i++)
        if (name == all[i].name)
            return &all[i];
    return nullptr;
}

} // namespace shell
