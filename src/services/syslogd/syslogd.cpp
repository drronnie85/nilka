#include "syslogd.h"

#include <nilka.h>

#include <stdio.h>
#include <time.h>

#include <string>

#include "system/i18n.h"
#include "system/notify.h"
#include "system/version.h"

namespace fs = nilka::fs;
namespace os = nilka::os;

namespace syslogd {

namespace {

constexpr uint64_t MAX_MESSAGES = 256 * 1024;
constexpr uint64_t MAX_CRASH = 64 * 1024;
constexpr uint32_t FLUSH_MS = 5000;

uint64_t pos = 0; // скільки з кільця вже у файлі

bool append(const char* path, const std::string& data, uint64_t max) {
    fs::Entry st{};
    if (fs::stat(path, st) && st.size + data.size() > max) {
        const std::string old = std::string(path) + ".1";
        fs::remove(old);
        fs::rename(path, old);
    }
    FILE* f = fs::open(path, "ab");
    if (!f)
        return false;
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
    return true;
}

std::string now() {
    const time_t t = time(nullptr);
    if (t < 1700000000) // годинник ще не синхронізовано
        return "time unknown";
    char b[32];
    struct tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", &tmv);
    return b;
}

void crashCheck() {
    std::string report;
    os::runInternal([&report] { // coredump читає flash напряму — не зі стеку в PSRAM
        report = nilka::syslog::crashReport();
    });
    const bool crashed = nilka::syslog::crashed();
    if (!crashed && report.empty())
        return;
    std::string out = "==== " + now() + "  " + nilkaVersion() + "  reset: " + nilka::sys::resetReason() + "\n";
    if (!report.empty())
        out += report;
    const std::string prev = nilka::syslog::previousBoot();
    if (!prev.empty())
        out += "---- log before reset:\n" + prev + (prev.back() == '\n' ? "" : "\n");
    out += "\n";
    if (append(CRASH, out, MAX_CRASH)) {
        os::log("[syslog] previous run %s -> %s\n", crashed ? "crashed" : "left a coredump", CRASH);
        if (!report.empty())
            os::runInternal([] {
                nilka::syslog::eraseCrash();
            });
        if (crashed)
            ui::notify(std::string(ui::tr("Previous run crashed")) + " - " + CRASH, 5000);
    }
}

void task(void*) {
    if (!fs::mounted(fs::FLASH) && !fs::mounted(fs::SD))
        return;
    fs::mkdir("/var/log");
    os::survive("syslogd", crashCheck);
    append(MESSAGES, "\n---- boot " + now() + "\n", MAX_MESSAGES);
    // Рядок про старт — до першого скидання кільця (os::log потрапить у кільце і далі у файл)
    os::log("[syslog] boot %s, reset: %s, %s\n", nilkaVersion(), nilka::sys::resetReason(), now().c_str());
    std::string chunk;
    for (;;) {
        os::survive("syslogd", [&] { // забракло — допише наступного разу
            chunk.clear();
            nilka::syslog::readFrom(pos, chunk);
            if (!chunk.empty() && !append(MESSAGES, chunk, MAX_MESSAGES))
                fs::mkdir("/var/log"); // картку вставили / вийняли — наступного разу
        });
        os::sleepMs(fs::mounted(fs::SD) ? FLUSH_MS : FLUSH_MS * 6); // flash — рідше (знос)
    }
}

} // namespace

void begin() {
    // Стек у PSRAM: flash — через проксі fs, coredump — os::runInternal
    os::startTask("syslogd", task, nullptr, NILKA_STACK(6144, 5120), 1, -1, true);
}

} // namespace syslogd
