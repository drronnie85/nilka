#include "http.h"
#include "filesystem.h"
#include "config.h"
#include "oom.h"
#include "os.h"

#include <mutex>
#include <deque>


namespace nilka {
namespace http {

const char* const USER_AGENT = "nilka/0.1 (ESP32 handheld; Lua)";

namespace {
os::RecursiveMutex jobsMutex;
// Таск один на всіх: кожну задачу виконує з uid і міткою застосунку того, хто її подав (запис file= — з його правами)
struct Queued {
    std::shared_ptr<Job> job;
    int uid, tag;
};
std::deque<Queued> jobs;
bool workerRunning = false;
constexpr uint32_t WORKER_IDLE_MS = NILKA_LITE ? 0 : 15000; // без PSRAM з'єднання не зберігаємо, а стек таску — 8 КБ потрібної RAM

void worker(void*) {
    uint32_t idleSince = os::millis();
    for (;;) {
        std::shared_ptr<Job> j;
        int uid = 0, tag = 0;
        jobsMutex.lock();
        if (!jobs.empty()) {
            j = jobs.front().job;
            uid = jobs.front().uid;
            tag = jobs.front().tag;
            jobs.pop_front();
        } else if (os::millis() - idleSince >= WORKER_IDLE_MS) {
            workerRunning = false;
            jobsMutex.unlock();
            closeIdle(); // давно без запитів — звільнити TLS
            return;
        }
        jobsMutex.unlock();
        if (!j) {
            os::sleepMs(10);
            continue;
        }
        os::setUid(uid);
        os::setAppTag(tag);
        if (!j->cancelled)
            if (!os::survive("http", [&] { j->response = execute(j->request); }))
                j->response.error = "out of memory";
        os::setUid(0);
        os::setAppTag(0);
        j->done = true;
        idleSince = os::millis();
    }
}
} // namespace

std::shared_ptr<Job> submit(Request r) {
    auto j = std::make_shared<Job>();
    j->request = std::move(r);
    bool start;
    {
        std::lock_guard<os::RecursiveMutex> g(jobsMutex);
        jobs.push_back({j, os::uid(), os::appTag()});
        start = !workerRunning;
        workerRunning = true;
    }
    // Стек у PSRAM: запис у /flash іде через проксі fs (os::runInternal). TLS-рукостискання — ~6 КБ стеку.
    if (start && !os::startTask("http", worker, nullptr, NILKA_STACK(10240, 8192), 2, 0, true)) {
        std::lock_guard<os::RecursiveMutex> g(jobsMutex); // інакше запит чекали б вічно
        workerRunning = false;
        for (Queued& q : jobs) {
            q.job->response.error = "out of memory";
            q.job->done = true;
        }
        jobs.clear();
    }
    return j;
}

void makeParents(const std::string& path) {
    for (size_t i = 1; (i = path.find('/', i)) != std::string::npos; i++)
        fs::mkdir(path.substr(0, i)); // уже є — не біда
}

} // namespace http
} // namespace nilka
