#include "procs.h"

#include <nilka.h>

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

int nextPid = 1;

} // namespace

int add(const std::string& kind, const std::string& name, std::function<void()> kill, int parent) {
    mtx().lock();
    const int pid = nextPid++;
    table().push_back({{pid, parent, kind, name, nilka::os::millis(), nilka::os::uid()}, std::move(kill)});
    mtx().unlock();
    return pid;
}

void rename(int pid, const std::string& name) {
    mtx().lock();
    for (Proc& p : table())
        if (p.info.pid == pid)
            p.info.name = name;
    mtx().unlock();
}

void setOwner(int pid, int uid) {
    mtx().lock();
    for (Proc& p : table())
        if (p.info.pid == pid)
            p.info.uid = uid;
    mtx().unlock();
}

bool mayKill(int pid) {
    bool r = false;
    mtx().lock();
    for (const Proc& p : table())
        if (p.info.pid == pid)
            r = nilka::os::uid() == 0 || p.info.uid == nilka::os::uid();
    mtx().unlock();
    return r;
}

void remove(int pid) {
    mtx().lock();
    auto& t = table();
    for (size_t i = 0; i < t.size(); i++)
        if (t[i].info.pid == pid) {
            t.erase(t.begin() + long(i));
            break;
        }
    mtx().unlock();
}

std::vector<Info> list() {
    std::vector<Info> r;
    mtx().lock();
    for (const Proc& p : table())
        r.push_back(p.info);
    mtx().unlock();
    return r;
}

bool kill(int pid) {
    std::function<void()> fn;
    mtx().lock();
    for (const Proc& p : table())
        if (p.info.pid == pid)
            fn = p.kill;
    const bool found = bool(fn);
    mtx().unlock();
    if (fn)
        fn(); // поза м'ютексом: зупинка може чекати / прибирати запис
    return found;
}

bool alive(int pid) {
    bool r = false;
    mtx().lock();
    for (const Proc& p : table())
        r = r || p.info.pid == pid;
    mtx().unlock();
    return r;
}

} // namespace procs
