#include "svc.h"

#include <nilka.h>

#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>

#include "services/cron/cron.h"
#include "services/ftp/ftp.h"
#include "services/network/network.h"
#include "services/ssh/ssh.h"
#include "services/telnet/telnet.h"
#include "services/web/web.h"
#include "system/memguard.h"
#include "system/lua/manifest.h"
#include "system/lua/runtime.h"
#include "system/procs.h"
#include "system/users.h"
#include "system/shell/shell.h"

namespace svc {

namespace {

namespace os = nilka::os;
namespace fs = nilka::fs;

constexpr uint32_t STACK = NILKA_STACK(24 * 1024, 12 * 1024); // як luarunner: парсер Lua рекурсивний
constexpr uint32_t STOP_TIMEOUT = 5000; // м'яка зупинка, далі — переривання

// ---------------------------------------------------------------- вбудовані

struct Builtin {
    const char* name;
    const char* desc;
    bool (*enabled)();
    void (*setEnabled)(bool);
    std::string (*status)();
};

std::string wifiStatus() {
    if (!network::enabled())
        return "off";
    const std::string ip = nilka::wifi::ip();
    return nilka::wifi::state() == nilka::wifi::State::Connected ? "connected " + nilka::wifi::ssid() + " " + ip
           : nilka::wifi::apActive() ? "setup AP " + nilka::wifi::hostname() + " " + nilka::wifi::apIp()
                                     : "not connected";
}

std::string cronStatus() {
    return cron::enabled() ? cron::status() : "off";
}

bool always() {
    return true;
}

std::string syslogStatus() {
    return "running (/var/log/messages)";
}

const Builtin BUILTINS[] = {
    {"wifi", "WiFi (auto-reconnect)", network::enabled, network::setEnabled, wifiStatus},
    {"ssh", "SSH server, port 22", ssh::enabled, ssh::setEnabled, ssh::status},
    {"telnet", "telnet server, port 23", telnet::enabled, telnet::setEnabled, telnet::status},
    {"ftp", "FTP server, port 21", ftp::enabled, ftp::setEnabled, ftp::status},
    {"web", "web server, port 80 (OTA)", web::enabled, web::setEnabled, web::status},
    {"cron", "scheduler (/etc/crontab)", cron::enabled, cron::setEnabled, cronStatus},
    {"syslogd", "system log", always, nullptr, syslogStatus},
};

const Builtin* builtin(const std::string& name) {
    for (const Builtin& b : BUILTINS)
        if (name == b.name)
            return &b;
    return nullptr;
}

// ---------------------------------------------------------------- Lua

// Запуск сервісу (живе, поки працює таск; перезапуски — у тому самому таску)
struct Run {
    std::atomic<bool> stopReq{false};
    std::atomic<bool> kill{false};
    std::atomic<State> state{State::Running};
    std::atomic<uint32_t> since{0};
    std::atomic<int> restarts{0};
    std::atomic<int> pid{0};
    std::string status; // під mtx
};

struct Unit {
    std::string name;
    std::string exec; // шлях скрипта
    std::vector<std::string> args; // exec=скрипт арг1 "арг 2"
    std::string desc;
    std::string restart = "no";
    std::string user = "root";
    bool mic = false; // mic=yes: може слухати мікрофон
    bool screen = false; // screen=yes: полотно й діалоги на екрані (інакше — ні; діалоги -> nil)
    bool enabled = true;
    std::shared_ptr<Run> run; // nullptr — ще не запускали
    mutable bool manifestRead = false; // @provides — раз на запуск (стан питають часто)
    mutable std::vector<std::string> provides;
};

os::RecursiveMutex& mtx() {
    static os::RecursiveMutex m;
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

std::map<std::string, Unit>& units() {
    static std::map<std::string, Unit> u;
    return u;
}

// print і помилки — у лог "[NAME] ..."
class LogOutput : public shell::Output {
public:
    explicit LogOutput(std::string name) : name(std::move(name)) {
    }
    void write(const char* s, size_t n) override {
        for (size_t i = 0; i < n; i++) {
            if (s[i] == '\n') {
                os::log("[%s] %s\n", name.c_str(), line.c_str());
                line.clear();
            } else {
                line += s[i];
            }
        }
    }
    ~LogOutput() override {
        if (!line.empty())
            os::log("[%s] %s\n", name.c_str(), line.c_str());
    }

private:
    std::string name, line;
};

std::string trim(std::string s) {
    while (!s.empty() && strchr(" \t\r\n", s.back()))
        s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t'))
        i++;
    return s.substr(i);
}

std::string unitPath(const std::string& name) {
    return fs::join(DIR, name);
}

bool readUnit(const std::string& name, Unit& u) {
    const os::NoAppTag sys; // /etc застосункам закрита, а service.info — ні
    FILE* f = fs::open(unitPath(name), "r");
    if (!f)
        return false;
    u.name = name;
    char b[300];
    while (fgets(b, sizeof(b), f)) {
        const std::string line = trim(b);
        if (line.empty() || line[0] == '#')
            continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        if (k == "exec")
            luart::splitCommand(v, u.exec, u.args);
        else if (k == "desc")
            u.desc = v;
        else if (k == "restart")
            u.restart = v == "always" || v == "on-failure" ? v : "no";
        else if (k == "enabled")
            u.enabled = v == "yes" || v == "1" || v == "true" || v == "on";
        else if (k == "user" && !v.empty())
            u.user = v;
        else if (k == "screen")
            u.screen = v == "yes" || v == "1" || v == "true" || v == "on";
        else if (k == "mic")
            u.mic = v == "yes" || v == "1" || v == "true" || v == "on";
    }
    fclose(f);
    return !u.exec.empty();
}

// Значення поля — один рядок: "опис\nuser=root" дописав би чуже поле
std::string oneLine(std::string s) {
    for (char& c : s)
        if (c == '\n' || c == '\r')
            c = ' ';
    return s;
}

bool writeUnit(const Unit& u) {
    fs::mkdir(DIR);
    FILE* f = fs::open(unitPath(u.name), "w");
    if (!f)
        return false;
    std::string exec = u.exec;
    if (!u.args.empty())
        exec = luart::joinArgs({u.exec}) + " " + luart::joinArgs(u.args);
    fprintf(f, "exec=%s\nenabled=%s\nrestart=%s\n", oneLine(exec).c_str(), u.enabled ? "yes" : "no", u.restart.c_str());
    if (!u.desc.empty())
        fprintf(f, "desc=%s\n", oneLine(u.desc).c_str());
    if (u.user != "root")
        fprintf(f, "user=%s\n", oneLine(u.user).c_str());
    if (u.screen)
        fprintf(f, "screen=yes\n");
    if (u.mic)
        fprintf(f, "mic=yes\n");
    fclose(f);
    return true;
}

bool active(const std::shared_ptr<Run>& r) {
    if (!r)
        return false;
    const State s = r->state;
    return s == State::Running || s == State::Stopping || s == State::Waiting;
}

void setState(Run& r, State s) {
    r.state = s;
    r.since = os::millis();
}

struct TaskArg {
    std::string name, exec, restart, user;
    std::vector<std::string> args;
    bool screen = false, mic = false;
    std::shared_ptr<Run> run;
};

void noUser(Run& r, const std::string& name, const std::string& user) {
    os::log("[svc] %s: unknown user %s, not started\n", name.c_str(), user.c_str());
    {
        Guard g;
        r.status = "unknown user " + user;
    }
    setState(r, State::Failed);
}

// Таск сервісу: запуск скрипта, перезапуски за політикою
void task(void* p) {
    std::unique_ptr<TaskArg> a(static_cast<TaskArg*>(p));
    Run* r = a->run.get();
    if (!users::become(a->user)) { // таск успадкував uid того, хто запустив (зазвичай root) — так працювати не можна
        noUser(*r, a->name, a->user);
        return;
    }
    uint32_t delay = 5000;
    for (;;) {
        bool ok = false, noMemory = false;
        const uint32_t started = os::millis();
        {
            LogOutput out(a->name);
            luart::Context ctx;
            ctx.out = &out;
            ctx.cwd = fs::parent(a->exec);
            ctx.service = a->name;
            ctx.screen = a->screen;
            ctx.mic = a->mic;
            ctx.userArgs = true; // exec= пише root
            ctx.aborted = [r] {
                return r->kill.load();
            };
            ctx.stopRequested = [r] {
                return r->stopReq.load();
            };
            ctx.setStatus = [r](const std::string& s) {
                Guard g;
                r->status = s;
            };
            lua_State* L = nullptr;
            os::survive("service", [&] { L = memguard::enough(memguard::Kind::Service, a->name) ? luart::open(&ctx) : nullptr; });
            if (L) {
                r->pid = ctx.pid;
                noMemory = !os::survive("service", [&] {
                    procs::rename(ctx.pid, "service " + a->name);
                    ok = luart::runFile(L, a->exec, a->args);
                });
                r->pid = 0;
                noMemory = noMemory || ctx.noMemory;
                luart::close(L);
            } else {
                out.print("out of memory\n");
                noMemory = true;
            }
        }
        {
            Guard g;
            r->status = noMemory ? "not enough memory" : "";
        }
        if (r->stopReq) {
            setState(*r, State::Stopped);
            break;
        }
        setState(*r, ok ? State::Finished : State::Failed);
        os::log("[svc] %s: %s\n", a->name.c_str(), stateName(r->state));
        // Без PSRAM пам'яті більше не стане: перезапуски лише раз у раз забирали б її в консолі й екранів
        const bool again = !(NILKA_LITE && noMemory) && (a->restart == "always" || (a->restart == "on-failure" && !ok));
        if (!again)
            break;
        // Пауза перед перезапуском (довго пропрацював — пауза знову з 5 с)
        if (os::millis() - started > 60000)
            delay = 5000;
        setState(*r, State::Waiting);
        for (uint32_t t = 0; t < delay && !r->stopReq; t += 100)
            os::sleepMs(100);
        if (r->stopReq) {
            setState(*r, State::Stopped);
            break;
        }
        delay = std::min<uint32_t>(delay * 2, 60000);
        r->restarts++;
        setState(*r, State::Running);
        os::log("[svc] %s: restart #%d\n", a->name.c_str(), r->restarts.load());
    }
}

// Під Guard
bool startUnit(Unit& u, std::string* err) {
    if (active(u.run))
        return true;
    fs::Entry e;
    if (!fs::stat(u.exec, e) || e.dir) {
        os::log("[svc] %s: %s not found\n", u.name.c_str(), u.exec.c_str());
        if (err)
            *err = u.exec + ": not found";
        return false;
    }
    users::User who;
    if (!users::find(u.user, who)) { // видалили користувача — не запускати ні від кого іншого
        u.run = std::make_shared<Run>();
        noUser(*u.run, u.name, u.user);
        if (err)
            *err = "unknown user " + u.user;
        return false;
    }
    if (who.uid == users::ROOT_UID && !users::rootOnlyPath(u.exec)) {
        os::log("[svc] %s: %s is writable by non-root users, refusing to run it as root\n", u.name.c_str(), u.exec.c_str());
        if (err)
            *err = u.exec + ": not a system path — root services run only from /usr, /etc, /rom or root's home (or set user=)";
        return false;
    }
    auto r = std::make_shared<Run>();
    if (NILKA_LITE && !memguard::enough(memguard::Kind::Service, u.name)) { // таск зі стеком 12 КБ чекав би перезапусків даремно
        setState(*r, State::Failed);
        u.run = r;
        if (err)
            *err = "out of memory";
        return false;
    }
    setState(*r, State::Running);
    u.run = r;
    u.manifestRead = false;
    os::log("[svc] start %s (%s)\n", u.name.c_str(), u.exec.c_str());
    // Сервіс — сам по собі, з власною міткою (runFile), навіть якщо ввімкнув його застосунок: чужа мітка зникла б із ним
    const os::NoAppTag clean;
    os::startTask("svc", task, new TaskArg{u.name, u.exec, u.restart, u.user, u.args, u.screen, u.mic, r}, STACK, 1, 0, true); // стек у PSRAM
    return true;
}

// Сторож м'якої зупинки: не завершився за STOP_TIMEOUT — переривання
void stopWatch(void* p) {
    std::unique_ptr<std::shared_ptr<Run>> h(static_cast<std::shared_ptr<Run>*>(p));
    Run* r = h->get();
    for (uint32_t t = 0; t < STOP_TIMEOUT; t += 100) {
        if (!active(*h))
            return;
        os::sleepMs(100);
    }
    if (active(*h)) {
        r->kill = true;
        os::log("[svc] stop timeout: interrupted\n");
    }
}

// Під Guard
void stopUnit(Unit& u) {
    if (!active(u.run))
        return;
    std::shared_ptr<Run> r = u.run;
    r->stopReq = true;
    if (r->state == State::Running)
        setState(*r, State::Stopping);
    os::startTask("svc stop", stopWatch, new std::shared_ptr<Run>(r), 3072, 1, 0, true);
}

std::string baseName(const std::string& script) {
    std::string n = fs::basename(script);
    const size_t dot = n.rfind('.');
    if (dot != std::string::npos && dot > 0)
        n.resize(dot);
    // Застосунок-папка з main.lua / init.lua — ім'я папки
    if (n == "main" || n == "init")
        n = fs::basename(fs::parent(script));
    std::string s;
    for (char c : n)
        s += (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.') ? char(tolower((unsigned char)c)) : '_';
    return s.empty() ? "service" : s;
}

bool loadAll() {
    const os::NoAppTag sys;
    std::vector<fs::Entry> es;
    if (!fs::list(DIR, es))
        return false;
    Guard g;
    std::map<std::string, Unit> fresh;
    for (const fs::Entry& e : es) {
        if (e.dir || e.name[0] == '.' || builtin(e.name))
            continue;
        Unit u;
        if (!readUnit(e.name, u))
            continue;
        auto it = units().find(e.name);
        if (it != units().end())
            u.run = it->second.run;
        fresh[e.name] = std::move(u);
    }
    // Прибрані файли — зупинити
    for (auto& kv : units())
        if (!fresh.count(kv.first))
            stopUnit(kv.second);
    units() = std::move(fresh);
    return true;
}

bool endsWith(const std::string& s, const char* suf) {
    const size_t n = strlen(suf);
    return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}


Info infoOf(const Unit& u) {
    Info i;
    i.name = u.name;
    i.desc = u.desc;
    i.script = u.exec;
    i.args = luart::joinArgs(u.args);
    i.restart = u.restart;
    i.user = u.user;
    i.screen = u.screen;
    i.mic = u.mic;
    i.enabled = u.enabled;
    if (!u.manifestRead) {
        const os::NoAppTag sys;
        luart::Manifest m;
        u.manifestRead = luart::readManifest(u.exec, m);
        u.provides.clear();
        for (const perm::Provide& p : m.provides)
            u.provides.push_back(p.name);
    }
    i.provides = u.provides;
    if (u.run) {
        i.state = u.run->state;
        i.since = u.run->since;
        i.restarts = u.run->restarts;
        i.pid = u.run->pid;
        i.status = u.run->status;
    }
    if (i.status.empty())
        i.status = stateName(i.state);
    if (i.desc.empty()) {
        luart::Manifest m;
        if (luart::readManifest(u.exec, m))
            i.desc = !m.desc.empty() ? m.desc : m.name;
        if (i.desc.empty())
            i.desc = u.exec;
    }
    return i;
}

Info infoOf(const Builtin& b) {
    Info i;
    i.name = b.name;
    i.desc = b.desc;
    i.builtin = true;
    i.enabled = b.enabled();
    i.canStop = b.setEnabled != nullptr;
    i.status = b.status();
    i.state = i.enabled ? State::Running : State::Stopped;
    return i;
}

bool fail(std::string* err, const std::string& msg) {
    if (err)
        *err = msg;
    return false;
}

} // namespace

const char* stateName(State s) {
    switch (s) {
    case State::Running:
        return "running";
    case State::Stopping:
        return "stopping";
    case State::Waiting:
        return "restarting";
    case State::Finished:
        return "finished";
    case State::Failed:
        return "failed";
    default:
        return "stopped";
    }
}

void begin() {
    loadAll();
    Guard g;
    for (auto& kv : units())
        if (kv.second.enabled)
            startUnit(kv.second, nullptr);
}

void reload() {
    if (!nilka::os::requireRoot("service"))
        return;
    loadAll();
}

std::vector<Info> list() {
    std::vector<Info> v;
    for (const Builtin& b : BUILTINS)
        v.push_back(infoOf(b));
    Guard g;
    for (auto& kv : units())
        v.push_back(infoOf(kv.second));
    return v;
}

bool get(const std::string& name, Info& out) {
    if (const Builtin* b = builtin(name)) {
        out = infoOf(*b);
        return true;
    }
    Guard g;
    auto it = units().find(name);
    if (it == units().end())
        return false;
    out = infoOf(it->second);
    return true;
}

bool start(const std::string& name, std::string* err) {
    if (!nilka::os::requireRoot("service"))
        return fail(err, "permission denied");
    if (const Builtin* b = builtin(name)) {
        if (!b->setEnabled)
            return true;
        const os::NoAppTag clean; // як у startUnit: telnet, ssh, web... — не від імені застосунку, що їх увімкнув
        b->setEnabled(true);
        return true;
    }
    Guard g;
    auto it = units().find(name);
    if (it == units().end())
        return fail(err, name + ": unknown service");
    return startUnit(it->second, err);
}

bool stop(const std::string& name, std::string* err) {
    if (!nilka::os::requireRoot("service"))
        return fail(err, "permission denied");
    if (const Builtin* b = builtin(name)) {
        if (!b->setEnabled)
            return fail(err, name + " can't be stopped");
        b->setEnabled(false);
        return true;
    }
    Guard g;
    auto it = units().find(name);
    if (it == units().end())
        return fail(err, name + ": unknown service");
    stopUnit(it->second);
    return true;
}

bool waitStopped(const std::string& name, uint32_t timeoutMs) {
    for (uint32_t t = 0;; t += 50) {
        std::shared_ptr<Run> r;
        {
            Guard g;
            auto it = units().find(name);
            if (it == units().end())
                return true;
            r = it->second.run;
        }
        if (!active(r))
            return true;
        if (t >= timeoutMs)
            return false;
        os::sleepMs(50);
    }
}

bool restart(const std::string& name, std::string* err) {
    if (!nilka::os::requireRoot("service"))
        return fail(err, "permission denied");
    if (const Builtin* b = builtin(name)) {
        if (!b->setEnabled)
            return fail(err, name + " can't be restarted");
        b->setEnabled(false);
        os::sleepMs(300);
        const os::NoAppTag clean; // як у startUnit: telnet, ssh, web... — не від імені застосунку, що їх увімкнув
        b->setEnabled(true);
        return true;
    }
    if (!stop(name, err))
        return false;
    waitStopped(name, STOP_TIMEOUT + 1000);
    return start(name, err);
}

bool setEnabled(const std::string& name, bool on, std::string* err) {
    if (!nilka::os::requireRoot("service"))
        return fail(err, "permission denied");
    if (builtin(name))
        return on ? start(name, err) : stop(name, err);
    Guard g;
    auto it = units().find(name);
    if (it == units().end())
        return fail(err, name + ": unknown service");
    it->second.enabled = on;
    if (!writeUnit(it->second))
        return fail(err, std::string("can't write ") + unitPath(name));
    if (on)
        return startUnit(it->second, err);
    stopUnit(it->second);
    return true;
}

bool setBoot(const std::string& name, bool on, std::string* err) {
    if (!nilka::os::requireRoot("service"))
        return fail(err, "permission denied");
    Guard g;
    auto it = units().find(name);
    if (it == units().end())
        return fail(err, name + ": unknown Lua service");
    it->second.enabled = on;
    if (!writeUnit(it->second))
        return fail(err, std::string("can't write ") + unitPath(name));
    return true;
}

bool setRestart(const std::string& name, const std::string& policy, std::string* err) {
    if (!nilka::os::requireRoot("service"))
        return fail(err, "permission denied");
    if (policy != "no" && policy != "on-failure" && policy != "always")
        return fail(err, "restart: no | on-failure | always");
    Guard g;
    auto it = units().find(name);
    if (it == units().end())
        return fail(err, name + ": unknown Lua service");
    it->second.restart = policy;
    if (!writeUnit(it->second))
        return fail(err, std::string("can't write ") + unitPath(name));
    return true; // діє з наступного запуску
}

std::string add(const std::string& script, const std::string& name, std::string* err) {
    return add(script, name, err, AddOptions{});
}

std::string add(const std::string& script, const std::string& name, std::string* err, const AddOptions& o) {
    if (!nilka::os::requireRoot("service"))
        return fail(err, "permission denied"), "";
    fs::Entry e;
    if (!fs::stat(script, e) || e.dir)
        return fail(err, script + ": not found"), "";
    if ((o.user.empty() || o.user == "root") && !users::rootOnlyPath(script))
        return fail(err, script + ": not a system path — root services run only from /usr, /etc, /rom or root's home "
                                  "(or pass user=)"), "";
    if (!name.empty() && o.replace && !builtin(name)) { // зупинити старий БЕЗ блокування (таск бере mtx)
        stop(name);
        waitStopped(name, 6000);
    }
    Guard g;
    Unit u;
    u.exec = script;
    u.args = o.args;
    u.desc = oneLine(o.desc);
    u.user = o.user.empty() ? "root" : o.user;
    u.screen = o.screen;
    u.mic = o.mic;
    u.enabled = o.enabled;
    u.restart = o.restart == "always" || o.restart == "on-failure" ? o.restart : "no";
    if (!name.empty() && o.replace && !builtin(name) && units().count(name)) {
        u.name = name;
    } else if (!name.empty()) {
        if (builtin(name) || units().count(name))
            return fail(err, name + ": already exists"), "";
        u.name = name;
    } else {
        u.name = baseName(script);
        for (int n = 2; builtin(u.name) || units().count(u.name); n++)
            u.name = baseName(script) + "-" + std::to_string(n);
    }
    if (!writeUnit(u))
        return fail(err, std::string("can't write ") + unitPath(u.name)), "";
    Unit& ref = units()[u.name];
    ref = u;
    if (o.enabled && o.start)
        startUnit(ref, err);
    return u.name;
}

bool remove(const std::string& name, std::string* err) {
    if (!nilka::os::requireRoot("service"))
        return fail(err, "permission denied");
    if (builtin(name))
        return fail(err, name + " is built in");
    Guard g;
    auto it = units().find(name);
    if (it == units().end())
        return fail(err, name + ": unknown service");
    stopUnit(it->second);
    fs::remove(unitPath(name));
    units().erase(it);
    return true;
}

std::string serviceFor(const std::string& script) {
    Guard g;
    for (auto& kv : units())
        if (kv.second.exec == script)
            return kv.first;
    return "";
}

std::vector<std::string> commonScripts() {
    {
        Guard g;
        static bool loaded = false; // віджети й робочий стіл стартують раніше за svc::begin
        if (!loaded) {
            loaded = true;
            if (units().empty()) {
                const users::AsRoot r;
                loadAll();
            }
        }
    }
    std::vector<std::string> v;
    Guard g;
    for (const auto& kv : units())
        if (kv.second.user == users::SERVICE_USER)
            v.push_back(kv.second.exec);
    return v;
}

bool common(const std::string& script) {
    auto norm = [](const std::string& p) {
        std::string s = fs::canonical(p);
        for (char& c : s)
            c = char(tolower((unsigned char)c));
        return s;
    };
    const std::string k = norm(script);
    for (const std::string& s : commonScripts())
        if (norm(s) == k)
            return true;
    return false;
}

std::vector<std::string> runningLua() {
    std::vector<std::string> v;
    Guard g;
    for (auto& kv : units())
        if (active(kv.second.run))
            v.push_back(kv.first);
    return v;
}

} // namespace svc
