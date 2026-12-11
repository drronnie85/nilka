// Аплети оболонки (busybox-подібні). Кожен: void(Shell&, const Args&); args[0] — ім'я команди.
#include "commands.h"

#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <memory>

#include <nilka.h>

#include "services/network/network.h"
#include "system/lua/runtime.h"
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
    sh.o().printf("usage: %s\n", c ? c->usage : a[0].c_str());
    return false;
}

FILE* openOrComplain(Shell& sh, const std::string& path, const char* mode) {
    FILE* f = fs::open(path, mode);
    if (!f)
        sh.o().printf("%s: can't open\n", path.c_str());
    return f;
}

bool removeTree(const std::string& p) {
    fs::Entry e;
    if (!fs::stat(p, e))
        return false;
    if (e.dir) {
        std::vector<fs::Entry> list;
        fs::list(p, list);
        for (auto& c : list)
            removeTree(fs::join(p, c.name));
    }
    return fs::remove(p);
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
    fclose(out);
    return ok;
}

// Якщо ціль — папка, копіюємо/переносимо всередину під тим самим ім'ям
std::string targetPath(const std::string& src, const std::string& dst) {
    return isDir(dst) ? fs::join(dst, fs::basename(src)) : dst;
}

// ---------------------------------------------------------------- команди

void cmdHelp(Shell& sh, const Args&);

void cmdLs(Shell& sh, const Args& a) {
    const Opts o = parse(a);
    const std::string p = sh.resolve(o.rest.empty() ? "." : o.rest[0]);
    if (isRoot(p)) {
        for (const char* r : {fs::FLASH, fs::SD})
            if (fs::mounted(r))
                sh.o().printf("%s/\n", r + 1);
        return;
    }
    std::vector<fs::Entry> list;
    if (!fs::list(p, list)) {
        fs::Entry e;
        if (fs::stat(p, e))
            list.push_back(e);
        else
            return sh.o().printf("ls: %s: no such file or directory\n", p.c_str());
    }
    for (auto& e : list) {
        if (has(o, 'l'))
            sh.o().printf("%c %10s  %s%s\n", e.dir ? 'd' : '-', e.dir ? "" : fs::formatSize(e.size).c_str(), e.name.c_str(), e.dir ? "/" : "");
        else
            sh.o().printf("%s%s\n", e.name.c_str(), e.dir ? "/" : "");
    }
}

void cmdCd(Shell& sh, const Args& a) {
    const std::string p = sh.resolve(a.size() > 1 ? a[1] : "/");
    if (!isDir(p))
        return sh.o().printf("cd: %s: not a directory\n", p.c_str());
    sh.cwd = p;
}

void cmdPwd(Shell& sh, const Args&) {
    sh.o().printf("%s\n", sh.cwd.c_str());
}

void cmdCat(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++) {
        FILE* f = openOrComplain(sh, sh.resolve(a[i]), "rb");
        if (!f)
            continue;
        char buf[256];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
            sh.o().write(buf, n);
        fclose(f);
    }
}

void cmdHead(Shell& sh, const Args& a) {
    const Opts o = parse(a, true);
    if (o.rest.empty())
        return (void)need(sh, a, 99);
    FILE* f = openOrComplain(sh, sh.resolve(o.rest[0]), "rb");
    if (!f)
        return;
    int lines = o.n < 0 ? 10 : o.n;
    int c;
    while (lines > 0 && (c = fgetc(f)) != EOF) {
        const char ch = char(c);
        sh.o().write(&ch, 1);
        if (ch == '\n')
            lines--;
    }
    fclose(f);
}

void cmdHexdump(Shell& sh, const Args& a) {
    const Opts o = parse(a, true);
    if (o.rest.empty())
        return (void)need(sh, a, 99);
    FILE* f = openOrComplain(sh, sh.resolve(o.rest[0]), "rb");
    if (!f)
        return;
    const long limit = o.n < 0 ? 512 : o.n;
    unsigned char b[16];
    long off = 0;
    size_t n;
    while (off < limit && (n = fread(b, 1, sizeof(b), f)) > 0) {
        if (long(n) > limit - off)
            n = size_t(limit - off);
        char line[80];
        int p = snprintf(line, sizeof(line), "%08lx ", off);
        for (size_t i = 0; i < 16; i++)
            p += i < n ? snprintf(line + p, sizeof(line) - p, " %02x", b[i]) : snprintf(line + p, sizeof(line) - p, "   ");
        p += snprintf(line + p, sizeof(line) - p, "  ");
        for (size_t i = 0; i < n; i++)
            line[p++] = (b[i] >= 32 && b[i] < 127) ? char(b[i]) : '.';
        line[p] = 0;
        sh.o().printf("%s\n", line);
        off += long(n);
    }
    fclose(f);
}

void cmdWc(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    FILE* f = openOrComplain(sh, sh.resolve(a[1]), "rb");
    if (!f)
        return;
    long lines = 0, words = 0, bytes = 0;
    bool inWord = false;
    int c;
    while ((c = fgetc(f)) != EOF) {
        bytes++;
        if (c == '\n')
            lines++;
        const bool space = c == ' ' || c == '\n' || c == '\t' || c == '\r';
        if (!space && !inWord)
            words++;
        inWord = !space;
    }
    fclose(f);
    sh.o().printf("%7ld %7ld %7ld %s\n", lines, words, bytes, a[1].c_str());
}

void cmdEcho(Shell& sh, const Args& a) {
    size_t i = 1;
    bool newline = true;
    if (i < a.size() && a[i] == "-n") {
        newline = false;
        i++;
    }
    for (; i < a.size(); i++) {
        sh.o().print(a[i]);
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

void cmdMkdir(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++)
        if (!fs::mkdir(sh.resolve(a[i])))
            sh.o().printf("mkdir: can't create %s\n", a[i].c_str());
}

void cmdRm(Shell& sh, const Args& a) {
    const Opts o = parse(a);
    if (o.rest.empty())
        return (void)need(sh, a, 99);
    for (auto& r : o.rest) {
        const std::string p = sh.resolve(r);
        fs::Entry e;
        if (!fs::stat(p, e)) {
            sh.o().printf("rm: %s: no such file\n", r.c_str());
        } else if (e.dir && !has(o, 'r')) {
            sh.o().printf("rm: %s: is a directory (use -r)\n", r.c_str());
        } else if (!(e.dir ? removeTree(p) : fs::remove(p))) {
            sh.o().printf("rm: can't remove %s\n", r.c_str());
        }
    }
}

void cmdRmdir(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++)
        if (!isDir(sh.resolve(a[i])) || !fs::remove(sh.resolve(a[i])))
            sh.o().printf("rmdir: can't remove %s (not empty?)\n", a[i].c_str());
}

void cmdMv(Shell& sh, const Args& a) {
    if (!need(sh, a, 2))
        return;
    const std::string from = sh.resolve(a[1]);
    const std::string to = targetPath(from, sh.resolve(a[2]));
    // rename між /flash і /sd не працює — тоді копія + видалення
    if (!fs::rename(from, to) && !(copyFile(from, to) && fs::remove(from)))
        sh.o().printf("mv: can't move %s\n", a[1].c_str());
}

void cmdCp(Shell& sh, const Args& a) {
    if (!need(sh, a, 2))
        return;
    const std::string from = sh.resolve(a[1]);
    if (!copyFile(from, targetPath(from, sh.resolve(a[2]))))
        sh.o().printf("cp: can't copy %s\n", a[1].c_str());
}

void cmdDf(Shell& sh, const Args&) {
    sh.o().printf("%-8s %10s %10s %10s %4s\n", "Mount", "Size", "Used", "Free", "Use%");
    for (const char* r : {fs::FLASH, fs::SD}) {
        fs::Info i;
        if (!fs::info(r, i))
            continue;
        sh.o().printf(
            "%-8s %10s %10s %10s %3u%%\n", r, fs::formatSize(i.total).c_str(), fs::formatSize(i.used).c_str(), fs::formatSize(i.total - i.used).c_str(), unsigned(i.total ? i.used * 100 / i.total : 0)
        );
    }
}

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
void cmdPs(Shell& sh, const Args&) {
    std::vector<nilka::sys::Task> ts = nilka::sys::tasks();
    if (ts.empty()) {
        sh.o().printf("ps: no task info here\n");
        return;
    }
    std::sort(ts.begin(), ts.end(), [](const nilka::sys::Task& a, const nilka::sys::Task& b) {
        if (a.psramStack != b.psramStack)
            return !a.psramStack;
        return a.stack > b.stack;
    });
    sh.o().printf("%-16s %4s %3s %7s %7s %7s %s\n", "NAME", "CORE", "PRI", "STACK", "USED", "SPARE", "MEM");
    uint32_t internal = 0, spare = 0;
    for (const auto& t : ts) {
        char stack[12] = "?", used[12] = "?";
        if (t.stack) {
            snprintf(stack, sizeof(stack), "%u", unsigned(t.stack));
            snprintf(used, sizeof(used), "%u", unsigned(t.stack > t.stackFree ? t.stack - t.stackFree : 0));
        }
        char core[4] = "-";
        if (t.core >= 0)
            snprintf(core, sizeof(core), "%d", t.core);
        sh.o().printf("%-16s %4s %3d %7s %7s %7u %s\n", t.name.c_str(), core, t.priority, stack, used,
                      unsigned(t.stackFree), t.psramStack ? "psram" : "ram");
        if (!t.psramStack) {
            internal += t.stack;
            spare += t.stackFree;
        }
    }
    sh.o().printf("%u tasks; internal RAM stacks: %u bytes known, %u never used\n", unsigned(ts.size()),
                  unsigned(internal), unsigned(spare));
}

void cmdUptime(Shell& sh, const Args&) {
    const uint32_t s = nilka::os::millis() / 1000;
    sh.o().printf("up %u days, %02u:%02u:%02u\n", unsigned(s / 86400), unsigned(s / 3600 % 24), unsigned(s / 60 % 60), unsigned(s % 60));
}

void cmdUname(Shell& sh, const Args& a) {
    if (a.size() > 1 && a[1] == "-a") {
        const nilka::sys::Info i = nilka::sys::info();
        sh.o().printf("%s %s %s %s\n", NILKA_OS_NAME, NILKA_OS_VERSION, i.board, i.chip.c_str());
    } else {
        sh.o().printf("%s\n", NILKA_OS_NAME);
    }
}

void cmdIfconfig(Shell& sh, const Args&) {
    const nilka::sys::Info i = nilka::sys::info();
    sh.o().printf("wlan0  %s\n", wifi::toString(wifi::state()));
    if (!i.mac.empty())
        sh.o().printf("       HWaddr %s\n", i.mac.c_str());
    if (wifi::state() == wifi::State::Connected)
        sh.o().printf("       inet %s  ssid %s  rssi %d dBm\n", wifi::ip().c_str(), wifi::ssid().c_str(), wifi::rssi());
}

void cmdWifi(Shell& sh, const Args& a) {
    const std::string sub = a.size() > 1 ? a[1] : "status";
    if (sub == "status") {
        cmdIfconfig(sh, a);
    } else if (sub == "on" || sub == "off") {
        network::setEnabled(sub == "on");
    } else if (sub == "scan") {
        if (!wifi::startScan())
            return sh.o().print("wifi: off (wifi on)\n");
        std::vector<wifi::Network> nets;
        int n = -1;
        for (int t = 0; t < 100 && (n = wifi::scanResult(nets)) == -1; t++)
            nilka::os::sleepMs(100);
        if (n < 0)
            return sh.o().print("wifi: scan failed\n");
        for (auto& w : nets)
            sh.o().printf("%4d dBm  ch%-2u  %-9s %s%s\n", w.rssi, w.channel, w.security, w.ssid.c_str(), network::isSaved(w.ssid) ? "  [saved]" : "");
    } else if (sub == "connect" && a.size() > 2) {
        if (a.size() > 3)
            network::connect(a[2], a[3]);
        else if (!network::connectSaved(a[2]))
            network::connect(a[2], "");
        for (int t = 0; t < 200 && wifi::state() == wifi::State::Connecting; t++)
            nilka::os::sleepMs(100);
        if (wifi::state() == wifi::State::Connected)
            sh.o().printf("connected, ip %s\n", wifi::ip().c_str());
        else
            sh.o().printf("wifi: %s\n", wifi::toString(wifi::lastError()));
    } else if (sub == "disconnect") {
        network::disconnect();
    } else if (sub == "forget" && a.size() > 2) {
        network::forget(a[2]);
    } else {
        sh.o().print("usage: wifi [status|on|off|scan|connect SSID [PASS]|disconnect|forget SSID]\n");
    }
}

void cmdSleep(Shell& sh, const Args& a) {
    if (need(sh, a, 1))
        nilka::os::sleepMs(uint32_t(atof(a[1].c_str()) * 1000));
}

void cmdClear(Shell& sh, const Args&) {
    sh.o().print("\x1b[2J\x1b[H");
}

void cmdReboot(Shell& sh, const Args&) {
    sh.o().print("rebooting...\n");
    nilka::os::sleepMs(200);
    nilka::sys::reboot();
}

// lua            — REPL (exit — вийти)
// lua -e CODE    — виконати рядок
// lua FILE [ARG...]
void cmdLua(Shell& sh, const Args& a) {
    struct Vm {
        luart::Context ctx;
        lua_State* L = nullptr;
        ~Vm() {
            luart::close(L);
        }
    };
    auto vm = std::make_shared<Vm>();
    vm->ctx.out = &sh.o();
    vm->ctx.cwd = sh.cwd;
    vm->ctx.aborted = sh.interrupted;
    vm->L = luart::open(&vm->ctx);
    if (!vm->L)
        return sh.o().print("lua: out of memory\n");

    if (a.size() == 1) {
        sh.o().print("Lua 5.4 on nilka. 'exit' to leave, ^C interrupts.\n");
        sh.modePrompt = "> ";
        sh.mode = [vm](const std::string& line) {
            if (line == "exit" || line == "quit")
                return false;
            luart::replLine(vm->L, line);
            return true;
        };
    } else if (a[1] == "-e") {
        if (a.size() > 2)
            luart::runString(vm->L, a[2]);
    } else {
        const std::string path = sh.resolve(a[1]);
        vm->ctx.cwd = nilka::fs::parent(path);
        luart::runFile(vm->L, path, Args(a.begin() + 2, a.end()));
    }
}

void runScriptCmd(Shell& sh, const Args& a, bool subshell) {
    if (!need(sh, a, 1))
        return;
    const std::string path = sh.resolve(a[1]);
    if (!sh.runScript(path, Args(a.begin() + 1, a.end()), subshell)) // $0 — ім'я скрипта
        sh.o().printf("%s: can't open %s\n", a[0].c_str(), path.c_str());
}

void cmdSh(Shell& sh, const Args& a) {
    runScriptCmd(sh, a, true);
}

void cmdSource(Shell& sh, const Args& a) {
    runScriptCmd(sh, a, false);
}

void cmdExit(Shell& sh, const Args&) {
    sh.quit = true;
}

const Command COMMANDS[] = {
    {"help", "help", cmdHelp},
    {"busybox", "busybox", cmdHelp},
    {"ls", "ls [-l] [path]", cmdLs},
    {"cd", "cd [dir]", cmdCd},
    {"pwd", "pwd", cmdPwd},
    {"cat", "cat FILE...", cmdCat},
    {"head", "head [-n N] FILE", cmdHead},
    {"hexdump", "hexdump [-n BYTES] FILE", cmdHexdump},
    {"wc", "wc FILE", cmdWc},
    {"echo", "echo [-n] TEXT... [> FILE]", cmdEcho},
    {"touch", "touch FILE...", cmdTouch},
    {"mkdir", "mkdir DIR...", cmdMkdir},
    {"rm", "rm [-r] PATH...", cmdRm},
    {"rmdir", "rmdir DIR...", cmdRmdir},
    {"mv", "mv FROM TO", cmdMv},
    {"cp", "cp FROM TO", cmdCp},
    {"df", "df", cmdDf},
    {"free", "free", cmdFree},
    {"ps", "ps", cmdPs},
    {"uptime", "uptime", cmdUptime},
    {"uname", "uname [-a]", cmdUname},
    {"ifconfig", "ifconfig", cmdIfconfig},
    {"wifi", "wifi [status|on|off|scan|connect SSID [PASS]|disconnect|forget SSID]", cmdWifi},
    {"sleep", "sleep SECONDS", cmdSleep},
    {"clear", "clear", cmdClear},
    {"reboot", "reboot", cmdReboot},
    {"lua", "lua [-e CODE | FILE [ARG...]]", cmdLua},
    {"sh", "sh FILE [ARG...]  (or ./FILE.sh)", cmdSh},
    {"source", "source FILE [ARG...]  (or . FILE)", cmdSource},
    {".", ". FILE [ARG...]", cmdSource},
    {"exit", "exit", cmdExit},
    {"logout", "logout", cmdExit},
};

void cmdHelp(Shell& sh, const Args&) {
    sh.o().print("Commands (paths: /flash, /sd; redirect: > >>):\n");
    for (const Command& c : COMMANDS)
        sh.o().printf("  %s\n", c.usage);
}

} // namespace

const Command* findCommand(const std::string& name) {
    for (const Command& c : COMMANDS)
        if (name == c.name)
            return &c;
    return nullptr;
}

const Command* commands(size_t& count) {
    count = sizeof(COMMANDS) / sizeof(COMMANDS[0]);
    return COMMANDS;
}

} // namespace shell
