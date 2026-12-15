#include "procfs.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <nilka.h>

#include "system/procs.h"
#include "system/version.h"
#include "system/ui.h"
#include "system/feedback.h"
#include "services/network/network.h"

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

// Ціле з тексту запису ("50\n") -> v; false — не число
bool parseInt(const std::string& s, long& v) {
    char* end = nullptr;
    v = strtol(s.c_str(), &end, 10);
    if (end == s.c_str())
        return false;
    while (*end == ' ' || *end == '\n' || *end == '\r' || *end == '\t')
        end++;
    return *end == 0;
}

// Файл з одним числом: читання — get, запис — set (false на запис — помилка)
fs::VirtualFile number(std::function<long()> get, std::function<bool(long)> set = nullptr) {
    fs::VirtualFile f;
    f.read = [get] { return std::to_string(get()) + "\n"; };
    if (set)
        f.write = [set](const std::string& s) {
            long v;
            return parseInt(s, v) && set(v);
        };
    return f;
}

fs::VirtualFile text(std::function<std::string()> get) {
    fs::VirtualFile f;
    f.read = [get] { return get() + "\n"; };
    return f;
}

uint32_t ttyBaud = 9600;

bool ttyOpen() {
    namespace u = nilka::uart;
    return u::isOpen() || u::begin(ttyBaud);
}

// Перший рядок без пробілів по краях (echo NAME > файл)
std::string firstLine(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos)
        return "";
    const size_t e = s.find_first_of("\r\n", b);
    std::string r = s.substr(b, e == std::string::npos ? std::string::npos : e - b);
    while (!r.empty() && (r.back() == ' ' || r.back() == '\t'))
        r.pop_back();
    return r;
}

fs::VirtualFile hostnameFile() {
    fs::VirtualFile f;
    f.read = [] { return nilka::wifi::hostname() + "\n"; };
    f.write = [](const std::string& s) {
        const std::string h = firstLine(s);
        return !h.empty() && network::setHostname(h);
    };
    return f;
}

void addSys() {
    const std::string cls = std::string(fs::SYS) + "/class";
    if (ui::brightnessSupported()) {
        fs::addVirtual(cls + "/backlight/lcd/brightness",
                       number([] { return long(ui::brightness()); }, [](long v) {
                           if (v < 0 || v > 100)
                               return false;
                           ui::setBrightness(int(v));
                           return true;
                       }));
        fs::addVirtual(cls + "/backlight/lcd/max_brightness", number([] { return 100L; }));
    }
    namespace b = nilka::battery;
    const std::string bat = cls + "/power_supply/battery/";
    fs::addVirtual(bat + "present", number([] { return long(b::level() >= 0); }));
    fs::addVirtual(bat + "capacity", number([] { return long(b::level() < 0 ? 0 : b::level()); }));
    fs::addVirtual(bat + "voltage_now", number([] { return long(b::millivolts()) * 1000; })); // мкВ, як у Linux
    fs::addVirtual(bat + "status", text([] {
        if (b::level() < 0)
            return std::string("Unknown");
        if (b::external())
            return std::string(b::level() >= 100 ? "Full" : "Charging");
        return std::string("Discharging");
    }));
    fs::addVirtual(cls + "/power_supply/usb/online", number([] { return long(b::external()); }));
    fs::addVirtual(cls + "/net/wlan0/address", text([] { return sys::info().mac; }));
    fs::addVirtual(cls + "/net/wlan0/operstate", text([] {
        return std::string(nilka::wifi::state() == nilka::wifi::State::Connected ? "up" : "down");
    }));
    if (nilka::audio::available() || nilka::buzzer::available())
        fs::addVirtual(cls + "/sound/volume", number([] { return long(ui::feedback::volume()); }, [](long v) {
                           if (v < 0 || v > 100)
                               return false;
                           ui::feedback::setVolume(int(v));
                           return true;
                       }));
    if (nilka::vibro::available()) {
        fs::addVirtual(cls + "/vibro/enable", number([] { return long(ui::feedback::vibro()); }, [](long v) {
                           ui::feedback::setVibro(v != 0);
                           return true;
                       }));
        fs::VirtualFile pulse;
        pulse.write = [](const std::string& s) {
            unsigned ms = 0, strength = 100;
            if (sscanf(s.c_str(), "%u %u", &ms, &strength) < 1 || ms == 0 || ms > 5000 || strength > 100)
                return false;
            nilka::vibro::pulse(ms, int(strength));
            return true;
        };
        fs::addVirtual(cls + "/vibro/pulse", pulse);
    }
    if (nilka::uart::supported())
        fs::addVirtual(cls + "/tty/ttyS2/baud", number([] { return long(ttyBaud); }, [](long v) {
                           if (v < 300 || v > 2000000)
                               return false;
                           ttyBaud = uint32_t(v);
                           if (nilka::uart::isOpen()) {
                               nilka::uart::end();
                               nilka::uart::begin(ttyBaud);
                           }
                           return true;
                       }));
    fs::addVirtual(std::string(fs::PROC) + "/sys/kernel/hostname", hostnameFile());
}

// /etc/hostname і /etc/timezone, як у Linux, але віртуальні: значення живуть у NVS (prefs "wifi"/"host",
// "clock"/"tz"), тож не залежать від того, на якому томі зараз /etc (SD чи flash). Писати — лише root (/etc).
void addEtc() {
    fs::addVirtual("/etc/hostname", hostnameFile());
    fs::VirtualFile tz;
    tz.read = [] {
        namespace ts = nilka::timesync;
        const std::string cur = ts::timezone();
        size_t n;
        const ts::Zone* z = ts::zones(n);
        for (size_t i = 0; i < n; i++)
            if (cur == z[i].tz)
                return std::string(z[i].id) + "\n";
        return cur + "\n"; // свій POSIX TZ
    };
    tz.write = [](const std::string& s) {
        const std::string t = nilka::timesync::resolveZone(firstLine(s));
        if (t.empty() || !nilka::os::requireRoot("timezone"))
            return false;
        nilka::timesync::setTimezone(t);
        return true;
    };
    fs::addVirtual("/etc/timezone", tz);
}

void addDev() {
    const std::string dev = std::string(fs::DEV) + "/";
    fs::VirtualFile zero;
    zero.stream = [](uint8_t* b, size_t n) {
        memset(b, 0, n);
        return n;
    };
    fs::addVirtual(dev + "zero", zero);
    fs::VirtualFile rnd;
    rnd.stream = [](uint8_t* b, size_t n) {
        nilka::crypto::random(b, n);
        return n;
    };
    fs::addVirtual(dev + "random", rnd);
    fs::addVirtual(dev + "urandom", rnd);
    if (nilka::uart::supported()) {
        fs::VirtualFile tty;
        tty.write = [](const std::string& s) {
            return ttyOpen() && nilka::uart::write(reinterpret_cast<const uint8_t*>(s.data()), s.size()) == s.size();
        };
        tty.stream = [](uint8_t* b, size_t n) -> size_t {
            if (!ttyOpen())
                return 0;
            for (int waited = 0; waited < 2000; waited += 10) { // 2 с тиші — кінець файлу
                if (nilka::uart::available())
                    return nilka::uart::read(b, n);
                os::sleepMs(10);
            }
            return 0;
        };
        fs::addVirtual(dev + "ttyS2", tty);
    }
}

} // namespace

void begin() {
    addSys();
    addDev();
    addEtc();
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
