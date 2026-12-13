// Процеси й сервіси: ps (процеси; -T — таски FreeRTOS), top, jobs, kill, killall, service, crontab.
#include <algorithm>
#include <map>

#include "cmdutil.h"
#include "jobs.h"
#include "services/cron/cron.h"
#include "system/procs.h"
#include "system/svc.h"

namespace shell {

namespace os = nilka::os;
namespace fs = nilka::fs;

namespace {

std::string hms(uint32_t ms) {
    const uint32_t s = ms / 1000;
    char b[24];
    if (s >= 86400)
        snprintf(b, sizeof(b), "%ud%02u:%02u", unsigned(s / 86400), unsigned(s / 3600 % 24), unsigned(s / 60 % 60));
    else
        snprintf(b, sizeof(b), "%02u:%02u:%02u", unsigned(s / 3600), unsigned(s / 60 % 60), unsigned(s % 60));
    return b;
}

// Таски FreeRTOS (старий ps)
void printTasks(Shell& sh) {
    std::vector<nilka::sys::Task> ts = nilka::sys::tasks();
    if (ts.empty())
        return (void)sh.o().print("ps: no task info here\n");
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

void cmdPs(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    if (o.has('T') || o.has('t'))
        return printTasks(sh);
    const uint32_t now = os::millis();
    sh.o().printf("%5s %5s %-9s %-5s %s\n", "PID", "PPID", "TIME", "KIND", "CMD");
    for (const procs::Info& p : procs::list())
        sh.o().printf("%5d %5d %-9s %-5s %s\n", p.pid, p.parent, hms(now - p.started).c_str(), p.kind.c_str(),
                      p.name.c_str());
}

// top: таски з навантаженням процесора за інтервал; q / ^C — вийти
void cmdTop(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "dn");
    const bool live = sh.interactive() && !sh.piped;
    const int delay = o.value('d').empty() ? 2000 : int(atof(o.value('d').c_str()) * 1000);
    int iterations = o.n > 0 ? o.n : live ? 1 << 30 : 1;
    std::map<std::string, uint32_t> prev;
    uint32_t prevTotal = 0;
    for (const auto& t : nilka::sys::tasks(&prevTotal))
        prev[t.name] = t.runTime;
    if (prev.empty())
        return (void)sh.fail("top: no task info here\n");
    static const int cores = nilka::sys::info().cores;
    os::sleepMs(500); // перший замір — за пів секунди
    while (iterations-- > 0) {
        uint32_t total = 0;
        std::vector<nilka::sys::Task> ts = nilka::sys::tasks(&total);
        struct Row {
            const nilka::sys::Task* t;
            float cpu;
        };
        std::vector<Row> rows;
        const uint32_t dt = total - prevTotal;
        float sum = 0;
        for (const auto& t : ts) {
            float cpu = 0;
            const auto it = prev.find(t.name);
            if (dt && it != prev.end())
                cpu = float(t.runTime - it->second) * 100.0f / float(dt);
            rows.push_back({&t, cpu});
            if (t.name.compare(0, 4, "IDLE") != 0)
                sum += cpu;
        }
        std::sort(rows.begin(), rows.end(), [](const Row& x, const Row& y) {
            return x.cpu > y.cpu;
        });
        const auto ri = nilka::sys::heapInternal();
        const auto rp = nilka::sys::heapPsram();
        std::string s;
        if (live)
            s += "\x1b[H\x1b[2J";
        char b[200];
        snprintf(b, sizeof(b),
                 "top - up %s, %u tasks, CPU %.0f%% (of %d00%%)\nRAM %u/%u KB free (min %u), PSRAM %u/%u KB free\n\n",
                 hms(os::millis()).c_str(), unsigned(ts.size()), double(sum), cores,
                 unsigned(ri.free / 1024), unsigned(ri.total / 1024), unsigned(ri.minFree / 1024),
                 unsigned(rp.free / 1024), unsigned(rp.total / 1024));
        s += b;
        snprintf(b, sizeof(b), "%-16s %4s %3s %6s %7s %s\n", "NAME", "CORE", "PRI", "CPU%", "SPARE", "MEM");
        s += b;
        for (const Row& r : rows) {
            char core[4] = "-";
            if (r.t->core >= 0)
                snprintf(core, sizeof(core), "%d", r.t->core);
            snprintf(b, sizeof(b), "%-16s %4s %3d %6.1f %7u %s\n", r.t->name.c_str(), core, r.t->priority,
                     double(r.cpu), unsigned(r.t->stackFree), r.t->psramStack ? "psram" : "ram");
            s += b;
        }
        if (live)
            s += "\nq - quit";
        sh.o().print(s);
        prev.clear();
        for (const auto& t : ts)
            prev[t.name] = t.runTime;
        prevTotal = total;
        if (iterations <= 0)
            break;
        if (live) {
            const int k = sh.readByte(delay);
            if (k == 'q' || k == 'Q' || k == -2)
                break;
        } else {
            os::sleepMs(uint32_t(delay));
            if (sh.interrupted && sh.interrupted())
                break;
        }
    }
    if (live)
        sh.o().print("\n");
}

void cmdJobs(Shell& sh, const Args&) {
    for (const jobs::Info& j : jobs::list()) {
        if (j.done)
            sh.o().printf("[%d] Done (%d)  %s\n", j.pid, j.status, j.cmd.c_str());
        else
            sh.o().printf("[%d] Running  %s\n", j.pid, j.cmd.c_str());
    }
}

void cmdKill(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i][0] == '-')
            continue; // -9, -TERM — однаково
        const int pid = atoi(a[i].c_str());
        if (!procs::kill(pid))
            sh.fail("kill: (%s) - no such process\n", a[i].c_str());
    }
}

// Ім'я процесу як у Linux: перше слово команди без шляху ("/sd/lua/x.lua a" -> "x.lua")
std::string procName(const std::string& cmd) {
    return fs::basename(cmd.substr(0, cmd.find(' ')));
}

std::string stem(const std::string& name) {
    const size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

void cmdKillall(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    int n = 0;
    for (const procs::Info& p : procs::list())
        for (size_t i = 1; i < a.size(); i++)
            if (procName(p.name) == a[i] || stem(procName(p.name)) == a[i]) {
                procs::kill(p.pid);
                n++;
                break;
            }
    if (!n)
        sh.fail("killall: no process found\n");
}

// ---------------------------------------------------------------- service

std::string ago(uint32_t since) {
    return hms(os::millis() - since);
}

// Рядок рівно на w символів (UTF-8): обрізати або доповнити пробілами
std::string fit(const std::string& s, size_t w) {
    std::string r;
    size_t n = 0;
    for (size_t i = 0; i < s.size() && n < w; n++) {
        size_t len = 1;
        const unsigned char c = (unsigned char)s[i];
        if (c >= 0xF0)
            len = 4;
        else if (c >= 0xE0)
            len = 3;
        else if (c >= 0xC0)
            len = 2;
        r.append(s, i, len);
        i += len;
    }
    return r + std::string(w - n, ' ');
}

void printInfo(Shell& sh, const svc::Info& i, bool full) {
    if (!full) {
        // [ + ] — увімкнено (вбудований) / автозапуск (Lua); * — Lua-сервіс
        sh.o().printf(" [ %s ] %c %-10s %s %s\n", i.enabled ? "+" : "-", i.builtin ? ' ' : '*', i.name.c_str(), // ім'я — ASCII
                      fit(i.desc, 30).c_str(), i.status.c_str());
        return;
    }
    sh.o().printf("%s - %s\n", i.name.c_str(), i.desc.c_str());
    if (i.builtin) {
        sh.o().printf("   Active: %s\n   Status: %s\n", i.enabled ? "running" : "stopped", i.status.c_str());
        return;
    }
    sh.o().printf("   Script: %s\n   Boot:   %s\n   Restart: %s\n", i.script.c_str(),
                  i.enabled ? "enabled" : "disabled", i.restart.c_str());
    sh.o().printf("   Active: %s", svc::stateName(i.state));
    if (i.since)
        sh.o().printf(" (%s ago)", ago(i.since).c_str());
    if (i.restarts)
        sh.o().printf(", restarts: %d", i.restarts);
    if (i.pid)
        sh.o().printf(", pid %d", i.pid);
    sh.o().print("\n");
    if (i.status != svc::stateName(i.state))
        sh.o().printf("   Status: %s\n", i.status.c_str());
}

// Рядки системного логу цього сервісу ("[NAME] ..." і "[svc] NAME...")
void printLog(Shell& sh, const std::string& name, int last) {
    const std::string log = nilka::syslog::read();
    const std::string tag = "] [" + name + "] ", tag2 = "[svc] " + name, tag3 = "[svc] start " + name;
    std::vector<std::string> lines;
    for (size_t p = 0; p < log.size();) {
        size_t e = log.find('\n', p);
        if (e == std::string::npos)
            e = log.size();
        const std::string l = log.substr(p, e - p);
        if (l.find(tag) != std::string::npos || l.find(tag2 + ":") != std::string::npos || l.find(tag3 + " ") != std::string::npos)
            lines.push_back(l);
        p = e + 1;
    }
    for (size_t i = lines.size() > size_t(last) ? lines.size() - size_t(last) : 0; i < lines.size(); i++)
        sh.o().printf("%s\n", lines[i].c_str());
}

const char* SERVICE_USAGE = "usage: service [list]\n"
                            "       service NAME status|start|stop|restart|enable|disable|log [N]\n"
                            "       service NAME restart-policy no|on-failure|always\n"
                            "       service add SCRIPT [NAME]   (Lua service: enabled and started)\n"
                            "       service remove NAME\n"
                            "       service reload              (re-read /etc/services.d)\n";

void cmdService(Shell& sh, const Args& a) {
    if (a.size() < 2 || a[1] == "list" || a[1] == "--status-all" || a[1] == "-l") {
        for (const svc::Info& i : svc::list())
            printInfo(sh, i, false);
        return;
    }
    std::string err;
    if (a[1] == "help" || a[1] == "-h" || a[1] == "--help")
        return (void)sh.o().print(SERVICE_USAGE);
    if (a[1] == "reload") {
        svc::reload();
        return;
    }
    if (a[1] == "add") {
        if (a.size() < 3)
            return (void)sh.fail("%s", SERVICE_USAGE);
        const std::string n = svc::add(sh.resolve(a[2]), a.size() > 3 ? a[3] : "", &err);
        if (n.empty())
            return (void)sh.fail("service: %s\n", err.c_str());
        sh.o().printf("%s: added (%s/%s), started\n", n.c_str(), svc::DIR, n.c_str());
        return;
    }
    if (a[1] == "remove" || a[1] == "rm") {
        if (a.size() < 3)
            return (void)sh.fail("%s", SERVICE_USAGE);
        if (!svc::remove(a[2], &err))
            return (void)sh.fail("service: %s\n", err.c_str());
        sh.o().printf("%s: removed\n", a[2].c_str());
        return;
    }
    const std::string& name = a[1];
    svc::Info info;
    if (!svc::get(name, info))
        return (void)sh.fail("service: %s: unknown service\n", name.c_str());
    const std::string act = a.size() > 2 ? a[2] : "status";
    bool ok = true;
    if (act == "status") {
        printInfo(sh, info, true);
        if (!info.running())
            sh.status = 3;
        return;
    } else if (act == "log") {
        printLog(sh, name, a.size() > 3 ? atoi(a[3].c_str()) : 20);
        return;
    } else if (act == "start") {
        ok = svc::start(name, &err);
    } else if (act == "stop") {
        ok = svc::stop(name, &err);
        if (ok && !info.builtin && !svc::waitStopped(name, 6000))
            sh.o().printf("%s: still stopping\n", name.c_str());
    } else if (act == "restart") {
        ok = svc::restart(name, &err);
    } else if (act == "enable" || act == "disable") {
        ok = svc::setEnabled(name, act == "enable", &err);
    } else if (act == "restart-policy") {
        if (a.size() < 4)
            return (void)sh.fail("%s", SERVICE_USAGE);
        ok = svc::setRestart(name, a[3], &err);
    } else {
        return (void)sh.fail("%s", SERVICE_USAGE);
    }
    if (!ok)
        return (void)sh.fail("service: %s\n", err.c_str());
    os::sleepMs(50);
    if (svc::get(name, info))
        sh.o().printf("%s: %s%s\n", name.c_str(), info.builtin ? (info.enabled ? "started" : "stopped") : svc::stateName(info.state),
                      info.builtin ? "" : (info.enabled ? ", enabled at boot" : ", disabled at boot"));
}

void cmdCrontab(Shell& sh, const Args& a) {
    const std::string tab = cron::TABLE;
    if (a.size() < 2 || a[1] == "-l") {
        FILE* f = fs::open(tab, "rb");
        if (!f)
            return (void)sh.fail("crontab: no %s\n", tab.c_str());
        char buf[256];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
            sh.o().write(buf, n);
        fclose(f);
        return;
    }
    if (a[1] == "-r") {
        if (!fs::remove(tab))
            sh.fail("crontab: no %s\n", tab.c_str());
        return;
    }
    // crontab FILE / crontab - (stdin) — встановити
    std::string data;
    if (a[1] == "-") {
        if (!sh.in)
            return (void)sh.fail("crontab: no input\n");
        data = *sh.in;
    } else {
        FILE* f = fs::open(sh.resolve(a[1]), "rb");
        if (!f)
            return (void)sh.fail("crontab: %s: can't open\n", a[1].c_str());
        char buf[256];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
            data.append(buf, n);
        fclose(f);
    }
    FILE* f = fs::open(tab, "wb");
    if (!f)
        return (void)sh.fail("crontab: can't write %s\n", tab.c_str());
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
    sh.o().printf("crontab: installed to %s\n", tab.c_str());
}

} // namespace

extern const Command PROC_COMMANDS[] = {
    {"ps", "ps [-T]  (processes; -T - FreeRTOS tasks)", cmdPs},
    {"top", "top [-d SEC] [-n COUNT]  (q - quit)", cmdTop},
    {"jobs", "jobs  (background commands: CMD &)", cmdJobs},
    {"kill", "kill PID...", cmdKill},
    {"killall", "killall NAME...", cmdKillall},
    {"service", "service [list] | NAME status|start|stop|restart|enable|disable|log | add SCRIPT [NAME] | remove NAME", cmdService},
    {"crontab", "crontab [-l] | -r | FILE | -  (/etc/crontab: MIN HOUR DAY MONTH WEEKDAY COMMAND)", cmdCrontab},
};
extern const size_t PROC_COMMANDS_COUNT = sizeof(PROC_COMMANDS) / sizeof(PROC_COMMANDS[0]);

} // namespace shell
