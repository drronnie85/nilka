// BLE-клавіатура у симуляторі: дві вигадані; "Keychron K3" просить код. Друкує за неї клавіатура ПК (--kbd).
#ifdef NILKA_SIM
#include "../blekbd.h"
#include "../config.h"
#include "../os.h"
#include "../prefs.h"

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
} // namespace nilka
#endif
#endif
