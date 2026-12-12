#include "procfs.h"

#include <stdarg.h>
#include <stdio.h>

#include <nilka.h>

#include "system/procs.h"
#include "system/version.h"

namespace procfs {

namespace {

namespace os = nilka::os;
namespace fs = nilka::fs;
namespace sys = nilka::sys;

std::string fmt(const char* f, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    return buf;
}

std::string meminfo() {
    const sys::Heap r = sys::heapInternal();
    const sys::Heap p = sys::heapPsram();
    std::string s;
    s += fmt("MemTotal:      %8u kB\n", unsigned(r.total / 1024));
    s += fmt("MemFree:       %8u kB\n", unsigned(r.free / 1024));
    s += fmt("MemMinFree:    %8u kB\n", unsigned(r.minFree / 1024));
    s += fmt("MemLargest:    %8u kB\n", unsigned(r.largest / 1024));
    s += fmt("PsramTotal:    %8u kB\n", unsigned(p.total / 1024));
    s += fmt("PsramFree:     %8u kB\n", unsigned(p.free / 1024));
    s += fmt("PsramMinFree:  %8u kB\n", unsigned(p.minFree / 1024));
    s += fmt("PsramLargest:  %8u kB\n", unsigned(p.largest / 1024));
    return s;
}

std::string cpuinfo() {
    const sys::Info i = sys::info();
    std::string s;
    for (int c = 0; c < i.cores; c++) {
        s += fmt("processor\t: %d\n", c);
        s += fmt("model name\t: %s\n", i.chip.c_str());
        if (i.cpuMhz)
            s += fmt("cpu MHz\t\t: %d\n", i.cpuMhz);
        s += "\n";
    }
    s += fmt("board\t\t: %s\n", i.board);
    s += fmt("flash\t\t: %u MiB\n", unsigned(i.flash / (1024 * 1024)));
    s += fmt("psram\t\t: %u MiB\n", unsigned(i.psram / (1024 * 1024)));
    if (!i.mac.empty())
        s += "mac\t\t: " + i.mac + "\n";
    s += fmt("reset reason\t: %s\n", i.resetReason);
    return s;
}

std::string mounts() {
    std::string s;
    for (const char* v : {fs::FLASH, fs::SD}) {
        if (!fs::mounted(v))
            continue;
        s += std::string(v == fs::FLASH ? "flash" : "sd") + " " + v + (v == fs::FLASH ? " littlefs rw 0 0\n" : " vfat rw 0 0\n");
    }
    s += "proc /proc proc ro 0 0\n";
    for (const fs::Mount& m : fs::mounts())
        s += m.source + " " + m.target + " none bind" + (m.readOnly ? ",ro" : "") + " 0 0\n";
    return s;
}

std::string tasks() {
    std::string s = "NAME             CORE PRI  STACK  SPARE MEM\n";
    for (const sys::Task& t : sys::tasks())
        s += fmt("%-16s %4d %3d %6u %6u %s\n", t.name.c_str(), t.core, t.priority, unsigned(t.stack),
                 unsigned(t.stackFree), t.psramStack ? "psram" : "ram");
    return s;
}

std::string processes() {
    std::string s = "PID PPID KIND START CMD\n";
    for (const procs::Info& p : procs::list())
        s += fmt("%d %d %s %u ", p.pid, p.parent, p.kind.c_str(), unsigned(p.started)) + p.name + "\n";
    return s;
}

std::string wifi() {
    namespace w = nilka::wifi;
    std::string s = std::string("state: ") + w::toString(w::state()) + "\n";
    if (w::state() == w::State::Connected) {
        s += "ssid: " + w::ssid() + "\n";
        s += "ip: " + w::ip() + "\n";
        s += fmt("rssi: %d dBm\n", int(w::rssi()));
    }
    s += "hostname: " + w::hostname() + "\n";
    return s;
}

std::string battery() {
    namespace b = nilka::battery;
    if (b::level() < 0 && !b::external())
        return "present: no\n";
    std::string s = fmt("present: %s\n", b::level() >= 0 ? "yes" : "no");
    if (b::level() >= 0)
        s += fmt("capacity: %d\nvoltage_mv: %d\n", b::level(), b::millivolts());
    s += fmt("external_power: %s\n", b::external() ? "yes" : "no");
    return s;
}

} // namespace

void begin() {
    fs::addProc("version", [] {
        return std::string("nilka ") + nilkaVersion() + " (" + nilkaCompiler() + ") " + sys::info().board + "\n";
    });
    fs::addProc("uptime", [] {
        const uint32_t ms = os::millis();
        return fmt("%u.%02u\n", unsigned(ms / 1000), unsigned(ms % 1000 / 10));
    });
    fs::addProc("meminfo", meminfo);
    fs::addProc("cpuinfo", cpuinfo);
    fs::addProc("mounts", mounts);
    fs::addProc("tasks", tasks);
    fs::addProc("processes", processes);
    fs::addProc("wifi", wifi);
    fs::addProc("battery", battery);
}

} // namespace procfs
