// Мережа й час: date. curl ping nslookup/host nc hostname wget — Lua-команди (rom/bin).
#include <time.h>

#include "cmdutil.h"

#ifndef NILKA_SIM
#include <sys/time.h>
#endif

namespace shell {

namespace os = nilka::os;
namespace fs = nilka::fs;
namespace net = nilka::net;
namespace http = nilka::http;

namespace {

bool interrupted(Shell& sh) {
    return sh.interrupted && sh.interrupted();
}

// date [+ФОРМАТ] | date -s "РРРР-ММ-ДД ГГ:ХХ[:СС]"
void cmdDate(Shell& sh, const Args& a) {
    if (a.size() > 2 && a[1] == "-s") {
        struct tm t = {};
        int y, mo, d, h = 0, mi = 0, s = 0;
        if (sscanf(a[2].c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) < 3)
            return (void)sh.fail("date: format: \"YYYY-MM-DD HH:MM[:SS]\"\n");
        t.tm_year = y - 1900;
        t.tm_mon = mo - 1;
        t.tm_mday = d;
        t.tm_hour = h;
        t.tm_min = mi;
        t.tm_sec = s;
        t.tm_isdst = -1;
#ifdef NILKA_SIM
        return (void)sh.fail("date: the simulator uses the PC clock\n");
#else
        const timeval tv = {mktime(&t), 0};
        settimeofday(&tv, nullptr);
#endif
    }
    const time_t now = time(nullptr);
    struct tm t;
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    if (t.tm_year + 1900 < 2024)
        sh.term().print("(clock not synchronized)\n");
    const char* fmt = a.size() > 1 && a[1][0] == '+' ? a[1].c_str() + 1 : "%a %Y-%m-%d %H:%M:%S %Z";
    char buf[128];
    strftime(buf, sizeof(buf), fmt, &t);
    sh.o().printf("%s\n", buf);
}

} // namespace

extern const Command NET_COMMANDS[] = {
    {"date", "date [+FORMAT] | date -s \"YYYY-MM-DD HH:MM[:SS]\"", cmdDate},
};
extern const size_t NET_COMMANDS_COUNT = sizeof(NET_COMMANDS) / sizeof(NET_COMMANDS[0]);

} // namespace shell
