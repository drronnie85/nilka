// Протокол із мостом btbridge (див. btbridge/src/main.cpp): кадри A5 5A <тип> <len LE16> <дані> <сума>.
// S3 -> міст: 'C' команда, 'P' PCM; міст -> S3: 'E' подія, 'G' кредит (uint32).
#include "btaudio.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "btaudio_link.h"
#include "config.h"
#include "os.h"
#include "prefs.h"

namespace nilka {
namespace btaudio {

const char* stateName(State s) {
    switch (s) {
        case State::Connecting:
            return "Connecting";
        case State::Connected:
            return "Connected";
        case State::Streaming:
            return "Playing";
        default:
            return "Not connected";
    }
}

#if NILKA_HAS_BTAUDIO

namespace {

const char* NS = "bt";
os::RecursiveMutex* mtx = nullptr; // стан, список, запис у канал
std::atomic<bool> alive{false};
std::atomic<State> cur{State::Idle};
std::atomic<bool> isScanning{false};
std::atomic<uint32_t> rev{1};
std::atomic<size_t> credits{0};
std::string peerAddr, peerNm;
std::vector<Device> found;
bool wanted = false, running = false; // під mtx
constexpr uint32_t PROBE_MS = 30000;

struct Guard {
    Guard() {
        mtx->lock();
    }
    ~Guard() {
        mtx->unlock();
    }
};

void bump() {
    rev++;
}

void sendFrame(uint8_t type, const void* data, size_t n) {
    uint8_t h[5] = {0xA5, 0x5A, type, uint8_t(n), uint8_t(n >> 8)};
    uint8_t sum = 0;
    for (size_t i = 0; i < n; i++)
        sum += static_cast<const uint8_t*>(data)[i];
    Guard g;
    if (!running)
        return;
    link::write(h, 5);
    link::write(static_cast<const uint8_t*>(data), n);
    link::write(&sum, 1);
}

void command(const std::string& c) {
    sendFrame('C', c.data(), c.size());
}

void onEvent(char* s) {
    os::log("[bt] %s\n", s);
    alive = true;
    char* arg = strchr(s, ' ');
    if (arg)
        *arg++ = 0;
    if (!strcmp(s, "state") && arg) {
        char st[16] = "", addr[24] = "";
        sscanf(arg, "%15s %23s", st, addr);
        const State n = !strcmp(st, "streaming") ? State::Streaming : !strcmp(st, "connected") ? State::Connected : !strcmp(st, "connecting") ? State::Connecting : State::Idle;
        if (n != State::Streaming)
            credits = 0;
        cur = n;
        Guard g;
        if (addr[0] && peerAddr != addr) {
            peerAddr = addr;
            // ім'я — зі списку знайдених, якщо там є
            peerNm.clear();
            for (const Device& d : found)
                if (d.addr == peerAddr)
                    peerNm = d.name;
            prefs::putString(NS, "peer", peerAddr);
            prefs::putString(NS, "pname", peerNm);
        }
    } else if (!strcmp(s, "found") && arg) {
        char addr[24] = "";
        int rssi = 0, pos = 0;
        if (sscanf(arg, "%23s %d %n", addr, &rssi, &pos) >= 2) {
            Guard g;
            Device d{addr, std::string(arg + pos), rssi};
            bool dup = false;
            for (Device& e : found)
                if (e.addr == d.addr) {
                    e.rssi = d.rssi;
                    if (d.name != "?")
                        e.name = d.name; // повтори пошуку бувають без імені — не затирати
                    dup = true;
                }
            if (!dup)
                found.push_back(d);
        }
    } else if (!strcmp(s, "scan")) {
        isScanning = false;
    } else if (!strcmp(s, "forgotten")) {
        Guard g;
        peerAddr.clear();
        peerNm.clear();
        prefs::remove(NS, "peer");
        prefs::remove(NS, "pname");
    }
    bump();
}

struct Parser {
    enum { S0, S1, TYPE, L0, L1, DATA, SUM } st = S0;
    uint8_t type = 0, sum = 0;
    uint16_t len = 0, pos = 0;
    uint8_t buf[256];

    void feed(uint8_t b) {
        switch (st) {
            case S0:
                st = b == 0xA5 ? S1 : S0;
                break;
            case S1:
                st = b == 0x5A ? TYPE : (b == 0xA5 ? S1 : S0);
                break;
            case TYPE:
                type = b;
                st = L0;
                break;
            case L0:
                len = b;
                st = L1;
                break;
            case L1:
                len |= uint16_t(b) << 8;
                pos = 0;
                sum = 0;
                st = len >= sizeof(buf) ? S0 : (len ? DATA : SUM);
                break;
            case DATA:
                buf[pos++] = b;
                sum += b;
                if (pos == len)
                    st = SUM;
                break;
            case SUM:
                st = S0;
                if (b != sum)
                    break;
                if (type == 'E') {
                    buf[len] = 0;
                    onEvent(reinterpret_cast<char*>(buf));
                } else if (type == 'G' && len == 4) {
                    uint32_t g;
                    memcpy(&g, buf, 4);
                    if (cur == State::Streaming)
                        credits += g;
                }
                break;
        }
    }
} parser;

void task(void*) {
    uint8_t chunk[256];
    uint32_t lastPing = 0;
    const uint32_t began = os::millis();
    for (;;) {
        size_t n;
        while ((n = link::read(chunk, sizeof(chunk))) > 0)
            for (size_t i = 0; i < n; i++)
                parser.feed(chunk[i]);
        // міст міг стартувати пізніше (і втратити наш запит) — питаємо стан, доки не озветься
        if (!alive && os::millis() - lastPing > 2000) {
            lastPing = os::millis();
            command("status");
        }
        {
            Guard g;
            const bool silent = !alive && os::millis() - began > PROBE_MS;
            if (silent)
                os::log("[bt] no bridge\n");
            if (!wanted || silent) {
                link::end();
                running = alive = isScanning = false;
                credits = 0;
                cur = State::Idle;
                break;
            }
        }
        os::sleepMs(alive ? 3 : 20);
    }
    bump();
}

// Під mtx
void start() {
    wanted = true;
    if (running || !link::begin())
        return;
    running = true;
    parser = Parser();
    os::NoAppTag clean; // спільна служба — не від імені застосунку, що перший її торкнувся
    if (!os::startTask("btlink", task, nullptr, 4096, 4, 0)) {
        link::end();
        running = false;
    }
}

} // namespace

bool supported() {
    return true;
}

bool available() {
    return alive;
}

void begin() {
    if (mtx)
        return;
    mtx = new os::RecursiveMutex();
    peerAddr = prefs::getString(NS, "peer");
    peerNm = prefs::getString(NS, "pname");
    if (enabled()) {
        Guard g;
        start();
    }
}

bool enabled() {
    return prefs::getString(NS, "enabled", "1") == "1";
}

void setEnabled(bool on) {
    if (!mtx || !os::requireRoot("btaudio enable"))
        return;
    prefs::putString(NS, "enabled", on ? "1" : "0");
    if (!on && alive)
        command("disconnect");
    Guard g;
    if (on)
        start();
    else
        wanted = false; // таск закриє порт сам
    bump();
}

State state() {
    return cur;
}

std::string peer() {
    if (!mtx)
        return "";
    Guard g;
    return peerAddr;
}

std::string peerName() {
    if (!mtx)
        return "";
    Guard g;
    return peerNm.empty() ? peerAddr : peerNm;
}

void scan() {
    if (!alive)
        return;
    {
        Guard g;
        found.clear();
    }
    isScanning = true;
    bump();
    command("scan");
}

bool scanning() {
    return isScanning;
}

std::vector<Device> devices() {
    if (!mtx)
        return {};
    Guard g;
    return found;
}

uint32_t revision() {
    return rev;
}

void connect(const std::string& addr, const std::string& name) {
    if (!alive || !os::requireRoot("btaudio connect"))
        return;
    {
        Guard g;
        peerAddr = addr;
        peerNm = name;
        prefs::putString(NS, "peer", addr);
        prefs::putString(NS, "pname", name);
    }
    isScanning = false;
    cur = State::Connecting;
    bump();
    command("connect " + addr);
}

void connectLast() {
    if (alive && os::requireRoot("btaudio connect"))
        command("connect");
}

void disconnect() {
    if (alive && os::requireRoot("btaudio disconnect"))
        command("disconnect");
}

void forget() {
    if (alive && os::requireRoot("btaudio forget"))
        command("forget");
}

size_t credit() {
    return cur == State::Streaming ? credits.load() : 0;
}

void writePcm(const int16_t* lr, size_t frames) {
    size_t bytes = frames * 4;
    const size_t c = credits.load();
    if (bytes > c)
        bytes = c & ~size_t(3);
    if (!bytes)
        return;
    credits -= bytes;
    const auto* p = reinterpret_cast<const uint8_t*>(lr);
    while (bytes) {
        const size_t n = bytes < 4096 ? bytes : 4096;
        sendFrame('P', p, n);
        p += n;
        bytes -= n;
    }
}

#else // !NILKA_HAS_BTAUDIO

bool supported() {
    return false;
}
bool available() {
    return false;
}
void begin() {
}
bool enabled() {
    return false;
}
void setEnabled(bool) {
}
State state() {
    return State::Idle;
}
std::string peer() {
    return "";
}
std::string peerName() {
    return "";
}
void scan() {
}
bool scanning() {
    return false;
}
std::vector<Device> devices() {
    return {};
}
uint32_t revision() {
    return 0;
}
void connect(const std::string&, const std::string&) {
}
void connectLast() {
}
void disconnect() {
}
void forget() {
}
size_t credit() {
    return 0;
}
void writePcm(const int16_t*, size_t) {
}

#endif

} // namespace btaudio
} // namespace nilka
