#include "procs.h"

#include <nilka.h>

#include <mutex>

namespace procs {

namespace {

struct Proc {
    Info info;
    std::function<void()> kill;
};

nilka::os::RecursiveMutex& mtx() {
    static nilka::os::RecursiveMutex m;
    return m;
}

std::vector<Proc>& table() {
    static std::vector<Proc> t;
    return t;
}

using Guard = std::lock_guard<nilka::os::RecursiveMutex>;

int nextPid = 1;

} // namespace

int add(const std::string& kind, const std::string& name, std::function<void()> kill, int parent) {
    Guard g(mtx());
    const int pid = nextPid++;
    table().push_back({{pid, parent, kind, name, nilka::os::millis(), nilka::os::uid()}, std::move(kill)});
    return pid;
}

void rename(int pid, const std::string& name) {
    Guard g(mtx());
    for (Proc& p : table())
        if (p.info.pid == pid)
            p.info.name = name;
}

void setOwner(int pid, int uid) {
    Guard g(mtx());
    for (Proc& p : table())
        if (p.info.pid == pid)
            p.info.uid = uid;
}

bool mayKill(int pid) {
    bool r = false;
    Guard g(mtx());
    for (const Proc& p : table())
        if (p.info.pid == pid)
            r = nilka::os::uid() == 0 || p.info.uid == nilka::os::uid();
    return r;
}

void remove(int pid) {
    Guard g(mtx());
    auto& t = table();
    for (size_t i = 0; i < t.size(); i++)
        if (t[i].info.pid == pid) {
            t.erase(t.begin() + long(i));
            break;
        }
}

std::vector<Info> list() {
    std::vector<Info> r;
    Guard g(mtx());
    for (const Proc& p : table())
        r.push_back(p.info);
    return r;
}

bool kill(int pid) {
    std::function<void()> fn;
    {
        Guard g(mtx());
        for (const Proc& p : table())
            if (p.info.pid == pid)
                fn = p.kill;
    }
    if (!fn)
        return false;
    fn(); // поза м'ютексом: зупинка може чекати / прибирати запис
    return true;
}

bool alive(int pid) {
    bool r = false;
    Guard g(mtx());
    for (const Proc& p : table())
        r = r || p.info.pid == pid;
    return r;
}

} // namespace procs
