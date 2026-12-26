#include "cron.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <atomic>
#include <map>
#include <vector>

#include <nilka.h>

#include "system/shell/jobs.h"
#include "system/shell/shell.h"
#include "system/users.h"

namespace cron {

namespace {

namespace os = nilka::os;
namespace fs = nilka::fs;

std::atomic<bool> on{true};
std::atomic<int> entries{-1}; // -1 — таблиці немає
std::atomic<bool> timeOk{false};

struct Entry {
    std::string spec[5]; // хв, год, день, міс, день тижня; spec[0] == "@reboot" — при старті
    std::string cmd;
};

// Поле: "*", "*/15", "1-5", "1,3,5", "0-30/10"
bool fieldMatch(const std::string& f, int v, int lo, int hi) {
    size_t i = 0;
    while (i < f.size()) {
        size_t e = f.find(',', i);
        if (e == std::string::npos)
            e = f.size();
        std::string part = f.substr(i, e - i);
        i = e + 1;
        int step = 1;
        const size_t sl = part.find('/');
        if (sl != std::string::npos) {
            step = atoi(part.c_str() + sl + 1);
            part = part.substr(0, sl);
            if (step < 1)
                step = 1;
        }
        int a = lo, b = hi;
        if (part != "*") {
            const size_t d = part.find('-');
            if (d == std::string::npos) {
                a = atoi(part.c_str());
                b = sl != std::string::npos ? hi : a;
            } else {
                a = atoi(part.substr(0, d).c_str());
                b = atoi(part.c_str() + d + 1);
            }
        }
        if (v >= a && v <= b && (v - a) % step == 0)
            return true;
    }
    return false;
}

bool due(const Entry& e, const struct tm& t) {
    const bool dom = fieldMatch(e.spec[2], t.tm_mday, 1, 31);
    const bool dow = fieldMatch(e.spec[4], t.tm_wday, 0, 7) || (t.tm_wday == 0 && fieldMatch(e.spec[4], 7, 0, 7));
    // як у cron: обидва поля задані (не *) — досить одного
    const bool day = (e.spec[2] != "*" && e.spec[4] != "*") ? (dom || dow) : (dom && dow);
    return fieldMatch(e.spec[0], t.tm_min, 0, 59) && fieldMatch(e.spec[1], t.tm_hour, 0, 23) && day &&
           fieldMatch(e.spec[3], t.tm_mon + 1, 1, 12);
}

bool load(std::vector<Entry>& out, std::map<std::string, std::string>& env) {
    out.clear();
    const nilka::os::NoAppTag sys;
    FILE* f = fs::open(TABLE, "rb");
    if (!f)
        return false;
    char buf[512];
    while (fgets(buf, sizeof(buf), f)) {
        std::string l = buf;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r'))
            l.pop_back();
        const size_t s = l.find_first_not_of(" \t");
        if (s == std::string::npos || l[s] == '#')
            continue;
        l = l.substr(s);
        // NAME=VALUE
        const size_t eq = l.find('='), sp = l.find_first_of(" \t");
        if (eq != std::string::npos && (sp == std::string::npos || eq < sp) && l[0] != '@' && l[0] != '*' &&
            !(l[0] >= '0' && l[0] <= '9')) {
            env[l.substr(0, eq)] = l.substr(eq + 1);
            continue;
        }
        Entry e;
        size_t p = 0;
        auto word = [&]() {
            while (p < l.size() && (l[p] == ' ' || l[p] == '\t'))
                p++;
            const size_t b = p;
            while (p < l.size() && l[p] != ' ' && l[p] != '\t')
                p++;
            return l.substr(b, p - b);
        };
        const std::string first = word();
        static const struct {
            const char* name;
            const char* spec[5];
        } macros[] = {{"@hourly", {"0", "*", "*", "*", "*"}},  {"@daily", {"0", "0", "*", "*", "*"}},
                      {"@midnight", {"0", "0", "*", "*", "*"}}, {"@weekly", {"0", "0", "*", "*", "0"}},
                      {"@monthly", {"0", "0", "1", "*", "*"}}, {"@yearly", {"0", "0", "1", "1", "*"}},
                      {"@reboot", {"@reboot", "", "", "", ""}}};
        bool macro = false;
        for (const auto& m : macros)
            if (first == m.name) {
                for (int i = 0; i < 5; i++)
                    e.spec[i] = m.spec[i];
                macro = true;
            }
        if (!macro) {
            e.spec[0] = first;
            for (int i = 1; i < 5; i++)
                e.spec[i] = word();
        }
        while (p < l.size() && (l[p] == ' ' || l[p] == '\t'))
            p++;
        e.cmd = l.substr(p);
        if (!e.cmd.empty() && (macro || !e.spec[4].empty()))
            out.push_back(e);
    }
    fclose(f);
    return true;
}

void run(const Entry& e, const std::map<std::string, std::string>& env) {
    const std::string home = users::homeOf(users::ROOT_UID);
    std::map<std::string, std::string> vars = {{"HOME", home}, {"PATH", shell::Shell::defaultPath(home)},
                                               {"USER", "root"}, {"SHELL", "sh"}};
    for (const auto& kv : env)
        vars[kv.first] = kv.second;
    const int pid = shell::jobs::start(e.cmd, "/", vars, "cron");
    os::log("[cron] %d: %s\n", pid, e.cmd.c_str());
}

void cronTask(void*) {
    std::vector<Entry> tab;
    std::map<std::string, std::string> env;
    os::sleepMs(3000); // після автозапуску й монтування
    entries = load(tab, env) ? int(tab.size()) : -1;
    if (on)
        for (const Entry& e : tab)
            if (e.spec[0] == "@reboot")
                run(e, env);
    long lastMinute = -1;
    for (;;) {
        os::sleepMs(1000);
        const time_t now = time(nullptr);
        struct tm t;
#ifdef _WIN32
        localtime_s(&t, &now);
#else
        localtime_r(&now, &t);
#endif
        timeOk = t.tm_year + 1900 >= 2024;
        if (!timeOk)
            continue;
        const long minute = long(now / 60);
        if (minute == lastMinute)
            continue;
        const bool firstCheck = lastMinute < 0;
        lastMinute = minute;
        os::survive("cron", [&] {
            env.clear();
            entries = load(tab, env) ? int(tab.size()) : -1;
            if (!on || firstCheck) // перша хвилина після синхронізації часу — лише запам'ятати
                return;
            for (const Entry& e : tab)
                if (e.spec[0] != "@reboot" && due(e, t))
                    run(e, env);
        });
    }
}

} // namespace

void begin() {
    on = nilka::prefs::getString("cron", "enabled", "1") == "1";
#if NILKA_LITE // таск — лише коли є розклад (новий — після перезапуску)
    std::vector<Entry> tab;
    std::map<std::string, std::string> env;
    if (!load(tab, env))
        return;
#endif
    os::startTask("cron", cronTask, nullptr, NILKA_STACK(6144, 5120), 1, -1, true); // стек у PSRAM: flash — через проксі
}

void setEnabled(bool v) {
    on = v;
    nilka::prefs::putString("cron", "enabled", v ? "1" : "0");
}

bool enabled() {
    return on;
}

std::string status() {
    {
        std::vector<Entry> tab;
        std::map<std::string, std::string> env;
        entries = load(tab, env) ? int(tab.size()) : -1; // свіже (після crontab)
    }
    if (entries < 0)
        return std::string("no ") + TABLE;
    if (!timeOk)
        return std::to_string(entries.load()) + " entries, waiting for time sync";
    return std::to_string(entries.load()) + " entries";
}

} // namespace cron
