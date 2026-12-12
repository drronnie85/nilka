#include "jobs.h"

#include <atomic>
#include <memory>

#include <nilka.h>

#include "shell.h"
#include "system/procs.h"

namespace shell {
namespace jobs {

namespace {

namespace os = nilka::os;

struct Job {
    int pid = 0;
    std::string cmd, cwd;
    std::map<std::string, std::string> env;
    std::atomic<bool> stop{false};
    std::atomic<bool> done{false};
    int status = 0;
};

os::RecursiveMutex& mtx() {
    static os::RecursiveMutex m;
    return m;
}

std::vector<std::shared_ptr<Job>>& all() {
    static std::vector<std::shared_ptr<Job>> v;
    return v;
}

// Вивід фонової команди — у лог, по рядку
class LogOutput : public Output {
public:
    explicit LogOutput(int pid) : pid(pid) {
    }
    ~LogOutput() override {
        flush();
    }
    void write(const char* s, size_t n) override {
        for (size_t i = 0; i < n; i++) {
            if (s[i] == '\n')
                flush();
            else if (s[i] != '\r' && line.size() < 512)
                line += s[i];
        }
    }
    void flush() {
        if (!line.empty())
            os::log("[job %d] %s\n", pid, line.c_str());
        line.clear();
    }

private:
    int pid;
    std::string line;
};

void jobTask(void* arg) {
    auto* holder = static_cast<std::shared_ptr<Job>*>(arg);
    std::shared_ptr<Job> j = *holder;
    delete holder;
    {
        LogOutput out(j->pid);
        Shell sh(out);
        sh.cwd = j->cwd;
        sh.env = j->env;
        sh.interrupted = [j] {
            return j->stop.load();
        };
        sh.exec(j->cmd);
        j->status = j->stop ? 130 : sh.status;
    }
    os::log("[job %d] done (%d): %s\n", j->pid, j->status, j->cmd.c_str());
    procs::remove(j->pid);
    j->done = true;
}

} // namespace

int start(const std::string& line, const std::string& cwd, const std::map<std::string, std::string>& env,
          const char* kind) {
    auto j = std::make_shared<Job>();
    j->cmd = line;
    while (!j->cmd.empty() && (j->cmd.back() == ' ' || j->cmd.back() == '\t'))
        j->cmd.pop_back();
    while (!j->cmd.empty() && (j->cmd[0] == ' ' || j->cmd[0] == '\t'))
        j->cmd.erase(0, 1);
    j->cwd = cwd;
    j->env = env;
    std::weak_ptr<Job> w = j;
    j->pid = procs::add(kind, j->cmd, [w] {
        if (auto p = w.lock())
            p->stop = true;
    });
    mtx().lock();
    all().push_back(j);
    mtx().unlock();
    // Стек у PSRAM (flash — через проксі); 24 КБ — як у консолі: shell + Lua
    os::startTask("job", jobTask, new std::shared_ptr<Job>(j), 24 * 1024, 1, -1, true);
    return j->pid;
}

std::vector<Info> list() {
    std::vector<Info> r;
    mtx().lock();
    auto& v = all();
    for (size_t i = 0; i < v.size();) {
        r.push_back({v[i]->pid, v[i]->cmd, v[i]->done.load(), v[i]->status});
        if (v[i]->done)
            v.erase(v.begin() + long(i));
        else
            i++;
    }
    mtx().unlock();
    return r;
}

} // namespace jobs
} // namespace shell
