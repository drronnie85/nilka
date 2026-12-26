#include "jobs.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>

#include <nilka.h>

#include "shell.h"
#include "system/procs.h"

namespace shell {
namespace jobs {

namespace {

namespace os = nilka::os;

constexpr size_t KEEP_DONE = 16;
// Менше вільної внутрішньої RAM — нових фонових команд не запускати: далі відмовляють картка, WiFi і fopen (abort)
constexpr uint32_t MIN_RAM = 32 * 1024;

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

using Guard = std::lock_guard<os::RecursiveMutex>;

std::vector<std::shared_ptr<Job>>& all() {
    static std::vector<std::shared_ptr<Job>> v;
    return v;
}

// Завершених пам'ятаємо небагато (для jobs і wait PID): інакше скрипт, що довго запускає щось через &, з'їдав усю RAM
void forgetOld() {
    auto& v = all();
    size_t done = 0;
    for (const auto& j : v)
        done += j->done;
    for (size_t i = 0; i < v.size() && done > KEEP_DONE;) {
        if (v[i]->done) {
            v.erase(v.begin() + long(i));
            done--;
        } else {
            i++;
        }
    }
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
        const bool ok = os::survive("job", [&] { sh.exec(j->cmd); });
        j->status = j->stop ? 130 : ok ? sh.status : 126;
    }
    os::log("[job %d] done (%d): %s\n", j->pid, j->status, j->cmd.c_str());
    // Копія змінних (~0,6 КБ внутрішньої RAM) завершеному не потрібна, а показує його лише команда jobs
    std::map<std::string, std::string>().swap(j->env);
    mtx().lock();
    j->done = true;
    forgetOld();
    mtx().unlock();
    procs::remove(j->pid);
}

} // namespace

int start(const std::string& line, const std::string& cwd, const std::map<std::string, std::string>& env,
          const char* kind) {
    if (nilka::sys::freeHeap() < MIN_RAM) {
        os::log("[jobs] not enough memory: %s\n", line.c_str());
        return 0;
    }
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
    {
        Guard g(mtx());
        all().push_back(j);
    }
    // Стек у PSRAM (flash — через проксі); розмір — shell + Lua
    auto* arg = new std::shared_ptr<Job>(j);
    if (os::startTask("job", jobTask, arg, STACK, 1, -1, true))
        return j->pid;
    delete arg;
    procs::remove(j->pid);
    mtx().lock();
    auto& v = all();
    v.erase(std::remove(v.begin(), v.end(), j), v.end());
    mtx().unlock();
    return 0;
}

int status(int pid) {
    mtx().lock();
    int r = 127;
    for (const auto& j : all())
        if (j->pid == pid)
            r = j->status;
    mtx().unlock();
    return r;
}

std::vector<Info> list() {
    std::vector<Info> r;
    Guard g(mtx());
    auto& v = all();
    for (size_t i = 0; i < v.size();) {
        r.push_back({v[i]->pid, v[i]->cmd, v[i]->done.load(), v[i]->status});
        if (v[i]->done)
            v.erase(v.begin() + long(i));
        else
            i++;
    }
    return r;
}

} // namespace jobs
} // namespace shell
