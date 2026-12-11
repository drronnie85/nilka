#include "autorun.h"

#include <nilka.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <stdio.h>
#include <string.h>
#include <memory>

#include "system/lua/runtime.h"
#include "system/shell/shell.h"

namespace autorun {

namespace {

namespace os = nilka::os;
namespace fs = nilka::fs;

constexpr uint32_t STACK = 24 * 1024; // як luarunner: парсер Lua рекурсивний

// print і помилки скрипта — у лог з назвою скрипта
class LogOutput : public shell::Output {
public:
    explicit LogOutput(std::string name) : name(std::move(name)) {
    }
    void write(const char* s, size_t n) override {
        for (size_t i = 0; i < n; i++) {
            if (s[i] == '\n') {
                os::log("[autorun %s] %s\n", name.c_str(), line.c_str());
                line.clear();
            } else {
                line += s[i];
            }
        }
    }
    ~LogOutput() override {
        if (!line.empty())
            os::log("[autorun %s] %s\n", name.c_str(), line.c_str());
    }

private:
    std::string name, line;
};

struct Run {
    std::string path;
    std::atomic<bool> stop{false};
    std::atomic<State> state{State::Running};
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

std::map<std::string, std::shared_ptr<Run>>& runs() {
    static std::map<std::string, std::shared_ptr<Run>> r;
    return r;
}

void task(void* arg) {
    auto* holder = static_cast<std::shared_ptr<Run>*>(arg);
    std::shared_ptr<Run> r = *holder;
    delete holder;
    bool ok = false;
    {
        LogOutput out(fs::basename(r->path));
        luart::Context ctx;
        ctx.out = &out;
        ctx.cwd = fs::parent(r->path);
        Run* raw = r.get();
        ctx.aborted = [raw] {
            return raw->stop.load();
        };
        if (lua_State* L = luart::open(&ctx)) {
            ok = luart::runFile(L, r->path);
            luart::close(L);
        } else {
            out.print("out of memory\n");
        }
    }
    r->state = r->stop ? State::Stopped : ok ? State::Finished : State::Failed;
    os::log("[autorun] %s: %s\n", r->path.c_str(), stateName(r->state));
}

void start(const std::string& path) {
    Guard g;
    auto it = runs().find(path);
    if (it != runs().end() && it->second->state == State::Running)
        return;
    fs::Entry e;
    if (!fs::stat(path, e) || e.dir) {
        os::log("[autorun] %s: not found\n", path.c_str());
        return;
    }
    auto r = std::make_shared<Run>();
    r->path = path;
    runs()[path] = r;
    os::log("[autorun] start %s\n", path.c_str());
    os::startTask("autorun", task, new std::shared_ptr<Run>(r), STACK, 1, 0, true); // стек у PSRAM
}

bool endsWith(const std::string& s, const char* suf) {
    const size_t n = strlen(suf);
    return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}

std::string readLink(const std::string& p) {
    std::string t;
    if (FILE* f = fs::open(p, "r")) {
        char b[256];
        if (fgets(b, sizeof(b), f))
            t = b;
        fclose(f);
    }
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' '))
        t.pop_back();
    return t;
}

} // namespace

const char* stateName(State s) {
    switch (s) {
    case State::Running:
        return "running";
    case State::Finished:
        return "finished";
    case State::Failed:
        return "error";
    default:
        return "stopped";
    }
}

std::vector<Entry> list() {
    std::vector<Entry> v;
    std::vector<fs::Entry> es;
    if (!fs::list(DIR, es))
        return v;
    for (const fs::Entry& e : es) {
        if (e.dir)
            continue;
        const std::string p = fs::join(DIR, e.name);
        if (endsWith(e.name, ".lua"))
            v.push_back({p, p, false});
        else if (endsWith(e.name, ".link")) {
            const std::string t = readLink(p);
            if (!t.empty())
                v.push_back({p, t, true});
        }
    }
    return v;
}

bool add(const std::string& script) {
    fs::mkdir(DIR);
    // NAME.lua.link; зайняте — NAME-2.lua.link ...
    const std::string base = fs::basename(script);
    std::string p = fs::join(DIR, base + ".link");
    fs::Entry st;
    for (int n = 2; fs::stat(p, st) && n < 100; n++)
        p = fs::join(DIR, base + "-" + std::to_string(n) + ".link");
    FILE* f = fs::open(p, "w");
    if (!f)
        return false;
    fprintf(f, "%s\n", script.c_str());
    fclose(f);
    start(script);
    return true;
}

void remove(const Entry& e) {
    fs::remove(e.file);
    Guard g;
    auto it = runs().find(e.target);
    if (it != runs().end()) {
        it->second->stop = true;
        runs().erase(it);
    }
}

State state(const std::string& path) {
    Guard g;
    auto it = runs().find(path);
    return it == runs().end() ? State::Stopped : it->second->state.load();
}

void begin() {
    luart::setServiceList([] {
        std::vector<std::string> names;
        Guard g;
        for (auto& kv : runs())
            if (kv.second->state == State::Running) {
                std::string n = fs::basename(kv.first);
                const size_t dot = n.rfind('.');
                if (dot != std::string::npos && dot > 0)
                    n.resize(dot);
                names.push_back(n);
            }
        return names;
    });
    for (const Entry& e : list())
        start(e.target);
}

} // namespace autorun
