// Процеси: ps (процеси; -T — таски FreeRTOS), jobs, kill, killall. top, crontab, service — Lua-команди (rom/bin).
#include <algorithm>
#include <map>

#include "cmdutil.h"
#include "jobs.h"
#include "terminal.h"
#include "services/cron/cron.h"
#include "system/procs.h"
#include "system/users.h"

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
    sh.o().printf("%-8s %5s %5s %-9s %-5s %s\n", "USER", "PID", "PPID", "TIME", "KIND", "CMD");
    for (const procs::Info& p : procs::list())
        sh.o().printf("%-8s %5d %5d %-9s %-5s %s\n", users::nameOf(p.uid).c_str(), p.pid, p.parent,
                      hms(now - p.started).c_str(), p.kind.c_str(), p.name.c_str());
}

void cmdJobs(Shell& sh, const Args&) {
    if (sh.listJobs) // задачі цього термінала ([1]+ Running ...)
        sh.listJobs(sh);
    for (const jobs::Info& j : jobs::list()) {
        if (j.done)
            sh.o().printf("[%d] Done (%d)  %s\n", j.pid, j.status, j.cmd.c_str());
        else
            sh.o().printf("[%d] Running  %s\n", j.pid, j.cmd.c_str());
    }
}

// wait [PID...] — без PID: усі, запущені через & цією оболонкою (рядком, скриптом)
void cmdWait(Shell& sh, const Args& a) {
    std::vector<int> pids;
    for (size_t i = 1; i < a.size(); i++)
        pids.push_back(atoi(a[i].c_str()));
    const bool all = pids.empty();
    if (all)
        pids = sh.children;
    for (int p : pids) {
        while (procs::alive(p)) {
            if (sh.interrupted && sh.interrupted()) {
                sh.status = 130;
                return;
            }
            nilka::os::sleepMs(10);
        }
        sh.status = jobs::status(p);
    }
    if (all) {
        sh.children.clear();
        sh.status = 0;
    }
}

void cmdKill(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++) {
        if (a[i][0] == '-')
            continue; // -9, -TERM — однаково
        const int pid = atoi(a[i].c_str());
        if (procs::alive(pid) && !procs::mayKill(pid))
            sh.fail("kill: (%s) - Operation not permitted\n", a[i].c_str());
        else if (!procs::kill(pid))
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
            if ((procName(p.name) == a[i] || stem(procName(p.name)) == a[i]) && procs::mayKill(p.pid)) {
                procs::kill(p.pid);
                n++;
                break;
            }
    if (!n)
        sh.fail("killall: no process found\n");
}

// ---------------------------------------------------------------- service

} // namespace

// Слово для командного рядка: з пробілами чи спецсимволами — в одинарних лапках
std::string quoteArg(const std::string& s) {
    if (!s.empty() && s.find_first_of(" \t\n'\"\\$`;&|<>*?()") == std::string::npos)
        return s;
    std::string r = "'";
    for (char c : s)
        r += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return r + "'";
}

// nohup CMD [ARGS] — фоном, не залежить від сеансу (вивід — у dmesg)
void cmdNohup(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    std::string line;
    for (size_t i = 1; i < a.size(); i++)
        line += (i > 1 ? " " : "") + quoteArg(a[i]);
    const int pid = jobs::start(line, sh.cwd, sh.env, "nohup");
    if (!pid) {
        sh.fail("nohup: can't start\n");
        return;
    }
    sh.o().printf("nohup: [%d] output goes to dmesg\n", pid);
}

void cmdWho(Shell& sh, const Args&) {
    const uint32_t now = nilka::os::millis();
    for (const Terminal::Session& s : Terminal::sessions()) {
        char when[24];
        if (s.loginTime) {
            struct tm t;
            #ifdef NILKA_SIM
            localtime_s(&t, &s.loginTime);
            #else
            localtime_r(&s.loginTime, &t);
            #endif
            strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &t);
        } else {
            const uint32_t m = (now - s.since) / 60000;
            snprintf(when, sizeof(when), "%u:%02u ago", unsigned(m / 60), unsigned(m % 60));
        }
        sh.o().printf("%-12s %-24s %s\n", s.user.c_str(), s.name.c_str(), when);
    }
}

// wall [TEXT] — повідомлення в усі сеанси (без тексту — stdin)
void cmdWall(Shell& sh, const Args& a) {
    std::string text;
    for (size_t i = 1; i < a.size(); i++)
        text += (i > 1 ? " " : "") + a[i];
    if (a.size() < 2) {
        if (!sh.in) {
            sh.fail("usage: wall TEXT  (or: echo TEXT | wall)\n");
            return;
        }
        text = *sh.in;
    }
    const std::string user = sh.getenv("USER");
    Terminal::wall(user.empty() ? "nilka" : user, text);
}

// fg / bg обробляє Terminal (рядок цілком); сюди доходять лише зі скриптів і конвеєрів
void cmdNoJobControl(Shell& sh, const Args& a) {
    sh.fail("%s: no job control here (only as a whole command line in a terminal)\n", a[0].c_str());
}

extern const Command PROC_COMMANDS[] = {
    {"fg", "fg [%N]  (bring a job to the foreground; ^Z - stop the running command)", cmdNoJobControl},
    {"bg", "bg [%N]  (continue a stopped job in the background)", cmdNoJobControl},
    {"ps", "ps [-T]  (processes; -T - FreeRTOS tasks)", cmdPs},
    {"jobs", "jobs  (this terminal: CMD &, ^Z; others: started with & inside scripts, nohup, cron)", cmdJobs},
    {"wait", "wait [PID...]  (until background commands started with & finish)", cmdWait},
    {"nohup", "nohup CMD [ARGS]  (in background, survives the session; output -> dmesg)", cmdNohup},
    {"who", "who  (open terminal sessions)", cmdWho},
    {"wall", "wall TEXT  (message to all terminals)", cmdWall},
    {"kill", "kill PID...", cmdKill},
    {"killall", "killall NAME...", cmdKillall},
};
extern const size_t PROC_COMMANDS_COUNT = sizeof(PROC_COMMANDS) / sizeof(PROC_COMMANDS[0]);

} // namespace shell
