// BLE-клавіатура у симуляторі: дві вигадані; "Keychron K3" просить код. Друкує за неї клавіатура ПК (--kbd).
// Спостерігач (ble): кілька вигаданих пристроїв — AirTag (відокремлений), Tile, SmartTag, iPhone, Mi Band.
#ifdef NILKA_SIM
#include "../ble.h"
#include "../blekbd.h"
#include "../config.h"
#include "../os.h"
#include "../prefs.h"

#include <mutex>
#include <stdio.h>

#if NILKA_HAS_BLEKBD
namespace nilka {
namespace blekbd {
namespace {
os::RecursiveMutex mtx;
Status st;
uint32_t since = 0;
std::vector<Device> found;

struct Guard {
    Guard() {
        mtx.lock();
    }
    ~Guard() {
        mtx.unlock();
    }
};

void set(State s) {
    st.state = s;
    st.revision++;
    since = os::millis();
}

void update() {
    const uint32_t t = os::millis() - since;
    if (st.state == State::Scanning && t > 1500) {
        found = {{"AA:BB:CC:00:00:01", "Logitech K380", -48}, {"AA:BB:CC:00:00:02", "Keychron K3", -61}};
        set(st.addr.empty() ? State::Idle : State::Waiting);
    } else if (st.state == State::Connecting && t > (st.passkey >= 0 ? 4000u : 1200u)) {
        st.passkey = -1;
        st.battery = 87;
        prefs::putString("blekbd", "addr", st.addr);
        prefs::putString("blekbd", "name", st.name);
        set(State::Connected);
    }
}
} // namespace

bool available() {
    return true;
}

bool setEnabled(bool on) {
    if (!os::requireRoot("blekbd"))
        return false;
    prefs::putInt("blekbd", "on", on);
    Guard g;
    set(State::Restart);
    return true;
}

void begin() {
    if (!enabled())
        return;
    Guard g;
    st.addr = prefs::getString("blekbd", "addr");
    st.name = prefs::getString("blekbd", "name");
    set(st.addr.empty() ? State::Idle : State::Waiting);
}

bool scan() {
    if (!os::requireRoot("blekbd scan"))
        return false;
    Guard g;
    found.clear();
    set(State::Scanning);
    return true;
}

std::vector<Device> devices() {
    Guard g;
    update();
    return found;
}

bool connect(const std::string& addr) {
    if (!os::requireRoot("blekbd connect"))
        return false;
    Guard g;
    for (const Device& d : found)
        if (d.addr == addr) {
            st.addr = addr;
            st.name = d.name;
            st.passkey = d.name[0] == 'K' ? 123456 : -1;
            set(State::Connecting);
            return true;
        }
    return false;
}

bool forget() {
    if (!os::requireRoot("blekbd forget"))
        return false;
    Guard g;
    st.addr = st.name = "";
    st.battery = -1;
    prefs::remove("blekbd", "addr");
    prefs::remove("blekbd", "name");
    set(State::Idle);
    return true;
}

Status status() {
    Guard g;
    update();
    return st;
}

} // namespace blekbd

namespace ble {
namespace {
uint32_t simStart = 0, simUntil = 0;
bool simOn = false;

std::string bytes(std::initializer_list<int> v) {
    std::string s;
    for (int b : v)
        s += char(b);
    return s;
}

struct Fake {
    const char* addr;
    bool random;
    int rssi;
    std::string adv, rsp;
};

const std::vector<Fake>& fakes() {
    static const std::vector<Fake> f = {
        // AirTag далеко від власника: Apple 0x004C, тип 0x12 (Find My), стан, ключ
        {"F1:22:33:44:55:66", true, -58,
         bytes({0x1E, 0xFF, 0x4C, 0x00, 0x12, 0x19, 0x10, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19,
                20, 21, 22, 0x01, 0x00}),
         ""},
        // Tile: сервіс 0xFEED
        {"E0:11:22:33:44:55", true, -71, bytes({0x02, 0x01, 0x06, 0x03, 0x03, 0xED, 0xFE, 0x05, 0x16, 0xED, 0xFE, 0x01, 0x02}),
         bytes({0x05, 0x09, 'T', 'i', 'l', 'e'})},
        // Galaxy SmartTag: дані сервісу 0xFD5A
        {"D4:AA:BB:CC:DD:EE", true, -66, bytes({0x02, 0x01, 0x06, 0x07, 0x16, 0x5A, 0xFD, 0x10, 0x20, 0x30, 0x40}), ""},
        // iPhone: Apple Nearby Info (0x10)
        {"6A:01:02:03:04:05", true, -49, bytes({0x02, 0x01, 0x1A, 0x0A, 0xFF, 0x4C, 0x00, 0x10, 0x05, 0x01, 0x18, 0x6C, 0x2E, 0x51}),
         ""},
        // Браслет з ім'ям
        {"C8:0F:10:AA:BB:CC", false, -77, bytes({0x02, 0x01, 0x06, 0x08, 0x09, 'M', 'i', ' ', 'B', 'a', 'n', 'd'}), ""},
    };
    return f;
}
} // namespace

bool available() {
    return true;
}

bool running() {
    return blekbd::enabled();
}

bool observe(uint32_t ms) {
    if (!running())
        return false;
    if (!simStart)
        simStart = os::millis();
    simUntil = os::millis() + ms;
    simOn = ms != 0;
    return true;
}

bool observing() {
    return simOn && int32_t(simUntil - os::millis()) > 0;
}

std::vector<std::string> simAds;
bool simAdv = false;

std::vector<Advert> adverts(uint32_t) {
    std::vector<Advert> out;
    if (!simStart)
        return out;
    const uint32_t now = os::millis();
    int i = 0;
    for (const Fake& f : fakes()) {
        Advert a;
        a.addr = f.addr;
        a.random = f.random;
        a.rssi = f.rssi + int((now / 700 + i * 3) % 7) - 3; // гуляє, як справжній
        a.first = simStart;
        a.last = now;
        a.count = (now - simStart) / 100 + 1;
        a.adv = f.adv;
        a.rsp = f.rsp;
        out.push_back(a);
        i++;
    }
    // Передавач: пачка «спаму» — нова випадкова адреса на кожен пакет (для перевірки детектора в симуляторі)
    if (simAdv && !simAds.empty()) {
        const uint32_t seed = now / 300; // нові адреси ~3 рази/с
        for (int k = 0; k < 18; k++) {
            uint32_t h = seed * 131 + k * 2654435761u;
            char b[18];
            snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X", (h >> 24) & 0xFF, (h >> 16) & 0xFF, (h >> 8) & 0xFF,
                     (h * 7) & 0xFF, (h * 13) & 0xFF, 0xC0 | (k & 0x3F));
            Advert a;
            a.addr = b;
            a.random = true;
            a.rssi = -40 - (k % 20);
            a.first = a.last = now;
            a.count = 1;
            a.adv = simAds[k % simAds.size()];
            out.push_back(a);
        }
    }
    return out;
}

void clear() {
    simStart = os::millis();
}

bool advertise(const std::vector<std::string>& ads, uint32_t) {
    if (!running())
        return false;
    simAds = ads;
    simAdv = !ads.empty();
    return true;
}

bool advertising() {
    return simAdv;
}

// HID-пристрій: уявний комп'ютер підключається за 1.5 с (перший раз — з кодом), звіти — у журнал
namespace hid {
namespace {
std::recursive_mutex hmtx;
Status hst;
bool hidOn = false, paired = false;
uint32_t hidSince = 0;

void update() {
    if (!hidOn || hst.state == State::Ready)
        return;
    const uint32_t t = os::millis() - hidSince;
    if (t > 1500 && hst.state == State::Advertising) {
        hst.state = State::Connected;
        hst.peer = "5C:F3:70:12:34:56";
        if (!paired)
            hst.passkey = 482915;
        hst.revision++;
    } else if (t > (paired ? 1800u : 6000u) && hst.state == State::Connected) {
        paired = true;
        hst.passkey = -1;
        hst.state = State::Ready;
        hst.revision++;
    }
}
} // namespace

bool start(const std::string&) {
    if (!running())
        return false;
    std::lock_guard<std::recursive_mutex> g(hmtx);
    if (!hidOn) {
        hidOn = true;
        simAdv = false;
        hidSince = os::millis();
        hst.state = State::Advertising;
        hst.revision++;
    }
    return true;
}

void stop() {
    std::lock_guard<std::recursive_mutex> g(hmtx);
    hidOn = false;
    hst = Status{State::Off, "", -1, 0, hst.revision + 1};
}

Status status() {
    std::lock_guard<std::recursive_mutex> g(hmtx);
    update();
    return hst;
}

bool keys(uint8_t mods, const uint8_t* codes, size_t n) {
    if (status().state != State::Ready)
        return false;
    std::string s;
    char b[8];
    for (size_t i = 0; i < n && i < 6; i++) {
        snprintf(b, sizeof(b), " %02X", codes[i]);
        s += b;
    }
    os::log("[blehid] keys mods=%02X%s\n", mods, s.c_str());
    return true;
}

bool consumer(uint16_t usage) {
    if (status().state != State::Ready)
        return false;
    os::log("[blehid] media %04X\n", usage);
    return true;
}

bool forget() {
    std::lock_guard<std::recursive_mutex> g(hmtx);
    paired = false;
    return running();
}

} // namespace hid
} // namespace ble
} // namespace nilka
#endif
#endif
