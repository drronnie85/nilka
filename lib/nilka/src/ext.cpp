// Піни розширення: сеанс із модулем extbridge (ESP-NOW), годинник, запити/відповіді, журнал налаштувань; власні піни плати.
// Протокол — docs/ext-protocol.md. Радіо й власні піни — ext_esp.cpp / sim/sim_ext.cpp (ext_backend.h).
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <new>

#include "ext.h"
#include "ext_backend.h"
#include "extlink.h"
#include "prefs.h"

namespace nilka {
namespace ext {

using namespace extp;
namespace b = backend;

namespace {

constexpr const char* NS = "ext";
constexpr uint32_t BEACON_MS = 200;
constexpr uint32_t HELLO_MS = 300;
constexpr uint32_t SEEK_MS = 250;
constexpr uint32_t CLOCK_MS = 500; // і живлення сеансу: модуль без кадрів 2 с — безпечний стан
constexpr uint32_t LOST_MS = 3000;
constexpr uint32_t PAIR_MS = 60000;
constexpr uint32_t REPLY_MS = 600;
constexpr int WAITERS = 8;
constexpr size_t RING = 2048;

os::RecursiveMutex& mtx() {
    static os::RecursiveMutex m;
    return m;
}

struct Guard {
    Guard() { mtx().lock(); }
    ~Guard() { mtx().unlock(); }
};

bool started = false;
uint32_t pairOk = 0;
bool en = false;
Source src = Source::Module;
std::atomic<State> st{State::Off};
bool radioOn = false;

bool isPaired = false;
uint8_t modMac[6] = {};
uint8_t lmk[16] = {};
uint8_t myMac[6] = {};
uint8_t sess = 1;
bool welcomed = false; // W отримано, читаємо словник

uint32_t lastHeard = 0, lastHello = 0, lastBeacon = 0, lastClock = 0, lastSeek = 0, pairUntil = 0;
KeyPair pairKey;
std::string err;

Info inf;
bool haveInfo = false;
std::string dictBuf;

struct Waiter {
    bool used = false;
    bool done = false;
    bool failed = false;
    uint8_t id = 0; // якої відповіді чекаємо
    uint8_t tag = 0;
    uint8_t key = 0; // pin/bus — для ERROR
    uint8_t req = 0; // id запиту — для ERROR
    uint8_t data[MAX_MTU];
    size_t n = 0;
};
Waiter* waiters = nullptr; // [WAITERS], у PSRAM (внутрішня RAM Knob на вагу золота)
os::Signal* waitSig[WAITERS];
uint8_t tagSeq = 0;

// годинник: зсув (мкс модуля - мкс хоста) з найменшим RTT за останні вибірки
struct Sample {
    uint32_t rtt;
    int64_t offset;
};
Sample samples[8];
int sampleCount = 0, sampleIdx = 0;
int64_t offset = 0;
uint32_t bestRtt = 0;
uint8_t clockTag = 0;
uint64_t clockT0 = 0;

os::Queue* events = nullptr;

struct Ring {
    uint8_t b[RING];
    size_t h = 0, t = 0, n = 0;
};
Ring* rings[3] = {};

std::map<uint16_t, std::vector<uint8_t>> journal; // ключ: id << 8 | pin/bus/port — повторюється після перепідключення

os::Signal* wake = nullptr;

void poke() {
    if (wake)
        wake->give();
}
Link* link = nullptr;

// ------------------------------------------------------------------ відправка
void linkSend(void*, const uint8_t* f, size_t n) {
    b::radioSend(modMac, f, n);
}

void onMessage(uint8_t id, const uint8_t* body, size_t len);

void linkDeliver(void*, uint8_t id, const uint8_t* body, size_t len) {
    onMessage(id, body, len);
}

bool localReply(uint8_t id, const uint8_t* body, size_t len) {
    onMessage(id, body, len);
    return true;
}

bool local() {
    return src == Source::Local && b::localSupported();
}

// Надіслати повідомлення (під Guard). false — немає зв'язку.
bool post(uint8_t id, const void* body, size_t n) {
    if (!started) {
        err = "ext::begin() not called";
        return false;
    }
    if (local()) {
        b::localHandle(id, static_cast<const uint8_t*>(body), n);
        return true;
    }
    if (st != State::Connected || !link) {
        err = "module not connected";
        return false;
    }
    if (!link->send(id, body, n)) {
        err = "link busy";
        return false;
    }
    poke();
    return true;
}

// Надіслати, чекаючи місця в черзі (великі записи UART). Не під Guard.
bool postWait(uint8_t id, const void* body, size_t n) {
    for (int i = 0; i < 150; i++) {
        {
            Guard g;
            if (local() || (st == State::Connected && link && link->room() >= n))
                return post(id, body, n);
            if (st != State::Connected) {
                err = "module not connected";
                return false;
            }
        }
        os::sleepMs(2);
    }
    Guard g;
    err = "link busy";
    return false;
}

void journalPut(uint8_t id, uint8_t key, const void* body, size_t n) {
    const uint8_t* p = static_cast<const uint8_t*>(body);
    journal[uint16_t(id << 8 | key)] = std::vector<uint8_t>(p, p + n);
}

void journalErase(uint8_t id, uint8_t key) {
    journal.erase(uint16_t(id << 8 | key));
}

// Запит з відповіддю: тіло = pre + tag + post. Повертає довжину відповіді (без тегу) або -1.
int request(uint8_t id, const uint8_t* pre, size_t preN, const uint8_t* post_, size_t postN, uint8_t replyId,
            uint8_t key, uint8_t* out, size_t outCap) {
    int slot = -1;
    {
        Guard g;
        if (!started) {
            err = "ext::begin() not called";
            return -1;
        }
        for (int i = 0; i < WAITERS; i++)
            if (!waiters[i].used) {
                slot = i;
                break;
            }
        if (slot < 0) {
            err = "too many requests";
            return -1;
        }
        Waiter& w = waiters[slot];
        w = Waiter{};
        w.used = true;
        w.id = replyId;
        w.tag = ++tagSeq;
        w.key = key;
        w.req = id;
        uint8_t body[MAX_MTU];
        size_t n = 0;
        memcpy(body, pre, preN);
        n += preN;
        body[n++] = w.tag;
        memcpy(body + n, post_, postN);
        n += postN;
        while (waitSig[slot]->wait(0)) {
        }
        if (!post(id, body, n)) {
            w.used = false;
            return -1;
        }
    }
    const bool got = waitSig[slot]->wait(REPLY_MS);
    Guard g;
    Waiter& w = waiters[slot];
    int r = -1;
    if (got && w.done && !w.failed) {
        r = int(w.n < outCap ? w.n : outCap);
        memcpy(out, w.data, size_t(r));
    } else if (!got && !w.done) {
        err = "no reply";
    }
    w.used = false;
    return r;
}

const char* errorText(uint8_t code) {
    switch (code) {
    case E_BAD_PIN:
        return "bad pin";
    case E_BAD_ARG:
        return "bad argument";
    case E_BUSY:
        return "pin busy";
    case E_UNSUPPORTED:
        return "unsupported";
    case E_OVERFLOW:
        return "overflow";
    case E_LATE:
        return "late";
    case E_NOT_SETUP:
        return "not set up";
    default:
        return "error";
    }
}

uint64_t hostTime(uint32_t m32) {
    const int64_t guess = int64_t(b::nowUs()) + offset; // мкс модуля зараз
    const int64_t full = guess + int32_t(m32 - uint32_t(guess));
    return uint64_t(full - offset);
}

void pushEvent(Event::Type t, uint8_t pin, uint16_t v, uint32_t m32) {
    Event e{t, pin, v, hostTime(m32)};
    events->send(&e);
}

void parseDictionary() {
    Info i;
    i.source = Source::Module;
    size_t p = 0;
    while (p < dictBuf.size()) {
        size_t e = dictBuf.find('\n', p);
        if (e == std::string::npos)
            e = dictBuf.size();
        const std::string line = dictBuf.substr(p, e - p);
        p = e + 1;
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "chip")
            i.chip = v;
        else if (k == "fw")
            i.firmware = v;
        else if (k == "mac")
            i.mac = v;
        else if (k == "i2c")
            i.i2c = atoi(v.c_str());
        else if (k == "uart")
            i.uart = atoi(v.c_str());
        else if (k == "pins" || k == "names") {
            size_t q = 0;
            while (q < v.size()) {
                size_t sp = v.find(' ', q);
                if (sp == std::string::npos)
                    sp = v.size();
                const std::string tok = v.substr(q, sp - q);
                q = sp + 1;
                const size_t c = tok.find(':');
                if (c == std::string::npos)
                    continue;
                const uint8_t g = uint8_t(atoi(tok.c_str()));
                const std::string rest = tok.substr(c + 1);
                if (k == "pins") {
                    uint8_t caps = 0;
                    for (char ch : rest)
                        caps |= ch == 'i' ? CAP_IN : ch == 'o' ? CAP_OUT : ch == 'a' ? CAP_ADC : ch == 'p' ? CAP_PWM
                                                                                         : ch == '!' ? CAP_STRAP : 0;
                    i.pins.push_back({g, caps, "GPIO" + std::to_string(g)});
                } else {
                    for (auto& pin : i.pins)
                        if (pin.gpio == g)
                            pin.name = rest;
                }
            }
        }
    }
    inf = i;
    haveInfo = true;
}

void replayJournal() {
    for (auto& kv : journal)
        post(uint8_t(kv.first >> 8), kv.second.data(), kv.second.size());
}

// Повідомлення від модуля / власних пінів (під Guard).
void onMessage(uint8_t id, const uint8_t* body, size_t len) {
    Reader r(body, len);
    lastHeard = os::millis();
    switch (id) {
    case M_IDENTIFY_R: {
        const uint16_t off = r.u16(), total = r.u16();
        if (!r.ok || off != dictBuf.size())
            break;
        dictBuf.append(reinterpret_cast<const char*>(body + 4), len - 4);
        if (local())
            break; // info() дочитує сам і розбирає
        if (dictBuf.size() < total && len > 4) {
            uint8_t q[2] = {uint8_t(dictBuf.size()), uint8_t(dictBuf.size() >> 8)};
            link->send(M_IDENTIFY, q, 2);
        } else {
            parseDictionary();
            st = State::Connected;
            os::log("[ext] connected: %s %s\n", inf.chip.c_str(), inf.mac.c_str());
            replayJournal();
            lastClock = 0; // одразу синхронізувати
        }
        break;
    }
    case M_CLOCK_R: {
        const uint8_t tag = r.u8();
        const uint64_t mod = r.u64();
        if (!r.ok || tag != clockTag || !clockT0)
            break;
        const uint64_t t0 = clockT0, t1 = b::nowUs();
        clockT0 = 0;
        samples[sampleIdx] = {uint32_t(t1 - t0), int64_t(mod) - int64_t(t0 + (t1 - t0) / 2)};
        sampleIdx = (sampleIdx + 1) % 8;
        if (sampleCount < 8)
            sampleCount++;
        int best = 0;
        for (int i = 1; i < sampleCount; i++)
            if (samples[i].rtt < samples[best].rtt)
                best = i;
        offset = samples[best].offset;
        bestRtt = samples[best].rtt;
        break;
    }
    case M_PIN_VALUE:
    case M_ADC_VALUE:
    case M_I2C_RESULT: {
        const uint8_t tag = r.u8();
        for (int i = 0; i < WAITERS; i++) {
            Waiter& w = waiters[i];
            if (w.used && !w.done && w.id == id && w.tag == tag) {
                w.n = len - 1;
                memcpy(w.data, body + 1, w.n);
                w.done = true;
                waitSig[i]->give();
                break;
            }
        }
        break;
    }
    case M_PIN_EVENT: {
        const uint8_t pin = r.u8(), v = r.u8();
        const uint32_t clk = r.u32();
        if (r.ok)
            pushEvent(Event::PinChange, pin, v, clk);
        break;
    }
    case M_ADC_REPORT: {
        const uint8_t pin = r.u8();
        const uint32_t clk = r.u32();
        const uint16_t mv = r.u16();
        if (r.ok)
            pushEvent(Event::Adc, pin, mv, clk);
        break;
    }
    case M_UART_DATA: {
        const uint8_t port = r.u8();
        if (!r.ok || port >= 3)
            break;
        if (!rings[port])
            rings[port] = new Ring;
        Ring& g = *rings[port];
        for (size_t i = 1; i < len; i++) {
            if (g.n == RING) { // переповнення — старе відкидаємо
                g.t = (g.t + 1) % RING;
                g.n--;
            }
            g.b[g.h] = body[i];
            g.h = (g.h + 1) % RING;
            g.n++;
        }
        break;
    }
    case M_ERROR: {
        const uint8_t msg = r.u8(), code = r.u8(), arg = r.u8();
        char buf[64];
        snprintf(buf, sizeof buf, "%s (msg 0x%02X, %u)", errorText(code), msg, arg);
        err = buf;
        if (code != E_LATE)
            os::log("[ext] module error: %s\n", buf);
        for (int i = 0; i < WAITERS; i++) {
            Waiter& w = waiters[i];
            if (w.used && !w.done && w.req == msg && w.key == arg) {
                w.done = w.failed = true;
                waitSig[i]->give();
                break;
            }
        }
        break;
    }
    default:
        break;
    }
}

// ------------------------------------------------------------------ радіо / сеанс (таск "ext")
bool wantRadio() {
    return st == State::Pairing || (en && isPaired && src == Source::Module);
}

void newSession() {
    sess = uint8_t(sess % 255 + 1);
    welcomed = false;
    haveInfo = false;
    dictBuf.clear();
    sampleCount = sampleIdx = 0;
    bestRtt = 0;
    offset = 0;
    clockT0 = 0;
    lastHello = 0;
}

void savePairing() {
    char hex[33];
    for (int i = 0; i < 16; i++)
        snprintf(hex + i * 2, 3, "%02x", lmk[i]);
    char m[13];
    for (int i = 0; i < 6; i++)
        snprintf(m + i * 2, 3, "%02x", modMac[i]);
    prefs::putString(NS, "mac", m);
    prefs::putString(NS, "lmk", hex);
}

bool parseHex(const std::string& s, uint8_t* out, size_t n) {
    if (s.size() != n * 2)
        return false;
    for (size_t i = 0; i < n; i++) {
        unsigned v = 0;
        if (sscanf(s.c_str() + i * 2, "%2x", &v) != 1)
            return false;
        out[i] = uint8_t(v);
    }
    return true;
}

void onFrame(const b::Rx& rx) {
    const uint8_t* f = rx.data;
    const size_t n = rx.len;
    if (n < 1)
        return;
    if (f[0] == K_OFFER) {
        // [O][ver][host mac 6][pub 32][chip]
        if (st != State::Pairing || n < 40 || memcmp(f + 2, myMac, 6))
            return;
        uint8_t key[16];
        if (!b::deriveLmk(pairKey, f + 8, myMac, rx.mac, key)) {
            err = "pairing crypto failed";
            return;
        }
        if (isPaired && memcmp(modMac, rx.mac, 6))
            b::radioRemovePeer(modMac);
        memcpy(modMac, rx.mac, 6);
        memcpy(lmk, key, 16);
        isPaired = true;
        en = true;
        pairOk++;
        savePairing();
        prefs::putString(NS, "enabled", "1");
        b::radioSetPeer(modMac, lmk);
        os::log("[ext] paired: %02X:%02X:%02X:%02X:%02X:%02X %.*s\n", modMac[0], modMac[1], modMac[2], modMac[3],
                modMac[4], modMac[5], int(n - 40), reinterpret_cast<const char*>(f + 40));
        st = State::Searching;
        newSession();
        return;
    }
    if (!isPaired || memcmp(rx.mac, modMac, 6))
        return;
    if (f[0] == K_WELCOME) {
        if (n >= 3 && f[2] == sess && !welcomed && st == State::Searching) {
            if (f[1] != VERSION)
                os::log("[ext] module protocol %u, ours %u\n", f[1], VERSION);
            welcomed = true;
            link->reset(sess);
            lastHeard = os::millis();
            const uint8_t q[2] = {0, 0};
            link->send(M_IDENTIFY, q, 2);
        }
        return;
    }
    if (f[0] == K_RESET) {
        if (st == State::Connected || welcomed) {
            os::log("[ext] module reset the session\n");
            st = State::Searching;
            newSession();
        }
        return;
    }
    if (f[0] == K_DATA && welcomed)
        link->receive(f, n, os::millis());
}

void tick() {
    const uint32_t now = os::millis();
    // власні піни
    if (local())
        b::localPoll();
    // радіо
    const bool want = wantRadio();
    if (want != radioOn) {
        if (want) {
            radioOn = b::radioStart(wake);
            if (!radioOn) {
                err = "radio start failed";
                en = false;
                st = State::Off;
                return;
            }
            b::ownMac(myMac);
            if (isPaired)
                b::radioSetPeer(modMac, lmk);
            b::radioPreferChannel(prefs::getInt(NS, "ch", 1));
        } else {
            b::radioStop();
            radioOn = false;
            newSession();
        }
    }
    if (!radioOn) {
        if (st != State::Pairing)
            st = State::Off;
        return;
    }
    b::Rx rx;
    while (b::radioReceive(rx))
        onFrame(rx);

    if (st == State::Pairing) {
        if (int32_t(now - pairUntil) >= 0) {
            os::log("[ext] pairing timeout\n");
            st = isPaired && en ? State::Searching : State::Off;
            newSession();
        } else if (int32_t(now - lastSeek) >= int32_t(SEEK_MS)) {
            lastSeek = now;
            uint8_t s[2 + 32] = {K_SEEK, VERSION};
            memcpy(s + 2, pairKey.pub, 32);
            b::radioBroadcast(s, sizeof s);
        }
        return;
    }
    if (st == State::Off)
        st = State::Searching;
    if (int32_t(now - lastBeacon) >= int32_t(BEACON_MS)) {
        lastBeacon = now;
        const uint8_t bcn[3] = {K_BEACON, VERSION, uint8_t(b::radioChannel())};
        b::radioBroadcast(bcn, 3);
    }
    if (st == State::Searching && !welcomed && int32_t(now - lastHello) >= int32_t(HELLO_MS)) {
        lastHello = now;
        const uint8_t h[3] = {K_HELLO, VERSION, sess};
        b::radioSend(modMac, h, 3);
    }
    if ((st == State::Connected || welcomed) && int32_t(now - lastHeard) > int32_t(LOST_MS)) {
        os::log("[ext] module lost\n");
        st = State::Searching;
        newSession();
    }
    if (st == State::Connected && int32_t(now - lastClock) >= int32_t(CLOCK_MS) && !clockT0) {
        lastClock = now;
        clockTag = ++tagSeq;
        clockT0 = b::nowUs();
        link->send(M_CLOCK, &clockTag, 1);
    } else if (clockT0 && b::nowUs() - clockT0 > 1000000) {
        clockT0 = 0; // відповідь загубилась
    }
    if (welcomed)
        link->poll(now);
}

void taskFn(void*) {
    for (;;) {
        int idle;
        {
            Guard g;
            tick();
            // власні піни — кожну 1 мс; радіо — скільки дозволяє лінк (кадр чи нова команда будять раніше); інакше — рідко
            idle = local() ? 1 : !radioOn ? 50 : welcomed ? link->waitMs(os::millis()) : 10;
        }
        wake->wait(idle);
    }
}

void ensureStarted() {
    if (started)
        return;
    started = true;
    wake = new os::Signal;
    waiters = new (os::reallocLarge(nullptr, sizeof(Waiter) * WAITERS)) Waiter[WAITERS];
    for (auto& s : waitSig)
        s = new os::Signal;
    events = new os::Queue(sizeof(Event), 64);
    link = new Link(MAX_MTU, 40, linkSend, linkDeliver, nullptr);
    os::startTask("ext", taskFn, nullptr, 6144, 4, 0, true);
}

} // namespace

// ------------------------------------------------------------------ API
bool supported() {
    return true;
}

bool hasLocal() {
    return b::localSupported();
}

void begin() {
    Guard g;
    isPaired = parseHex(prefs::getString(NS, "mac"), modMac, 6) && parseHex(prefs::getString(NS, "lmk"), lmk, 16);
    en = prefs::getString(NS, "enabled", "1") == "1";
    const std::string s = prefs::getString(NS, "source", hasLocal() ? "local" : "module");
    src = (s == "local" && hasLocal()) ? Source::Local : Source::Module;
    if (src == Source::Local)
        b::localStart(localReply);
    ensureStarted();
}

Source source() {
    Guard g;
    return src;
}

void setSource(Source s) {
    if (!os::requireRoot("ext source"))
        return;
    Guard g;
    if (s == Source::Local && !hasLocal())
        return;
    if (s == src)
        return;
    if (local())
        b::localHandle(M_SHUTDOWN, nullptr, 0);
    journal.clear();
    src = s;
    haveInfo = false;
    prefs::putString(NS, "source", s == Source::Local ? "local" : "module");
    if (s == Source::Local)
        b::localStart(localReply);
    poke();
}

void setEnabled(bool on) {
    if (!os::requireRoot("ext enable"))
        return;
    Guard g;
    en = on;
    prefs::putString(NS, "enabled", on ? "1" : "0");
    if (!on && st == State::Pairing)
        st = State::Off;
    poke();
}

bool enabled() {
    Guard g;
    return en;
}

State state() {
    return st;
}

bool ready() {
    Guard g;
    return local() || st == State::Connected;
}

const char* toString(State s) {
    switch (s) {
    case State::Off:
        return "off";
    case State::Searching:
        return "searching";
    case State::Connected:
        return "connected";
    case State::Pairing:
        return "pairing";
    }
    return "?";
}

bool paired() {
    Guard g;
    return isPaired;
}

std::string pairedMac() {
    Guard g;
    if (!isPaired)
        return "";
    char m[18];
    snprintf(m, sizeof m, "%02X:%02X:%02X:%02X:%02X:%02X", modMac[0], modMac[1], modMac[2], modMac[3], modMac[4],
             modMac[5]);
    return m;
}

void startPairing() {
    if (!os::requireRoot("ext pair"))
        return;
    Guard g;
    ensureStarted();
    if (!b::genKey(pairKey)) {
        err = "pairing crypto failed";
        return;
    }
    st = State::Pairing;
    welcomed = false;
    pairUntil = os::millis() + PAIR_MS;
    lastSeek = 0;
    os::log("[ext] pairing...\n");
    poke();
}

uint32_t pairingCount() {
    Guard g;
    return pairOk;
}

void stopPairing() {
    Guard g;
    if (st == State::Pairing) {
        st = isPaired && en ? State::Searching : State::Off;
        newSession();
    }
    poke();
}

void forget() {
    if (!os::requireRoot("ext forget"))
        return;
    Guard g;
    if (isPaired && radioOn)
        b::radioRemovePeer(modMac);
    isPaired = false;
    memset(modMac, 0, 6);
    memset(lmk, 0, 16);
    prefs::remove(NS, "mac");
    prefs::remove(NS, "lmk");
    if (st != State::Pairing)
        st = State::Off;
    newSession();
    poke();
}

LinkStats stats() {
    Guard g;
    LinkStats s{};
    if (link) {
        s.sent = link->stats.sent;
        s.resent = link->stats.resent;
        s.received = link->stats.received;
        s.dropped = link->stats.dropped;
    }
    s.rttUs = bestRtt;
    s.channel = radioOn ? b::radioChannel() : 0;
    return s;
}

bool info(Info& out) {
    {
        Guard g;
        if (!local()) {
            if (st != State::Connected || !haveInfo)
                return false;
            out = inf;
            return true;
        }
        if (haveInfo) {
            out = inf;
            return true;
        }
        dictBuf.clear();
        const uint8_t q[2] = {0, 0};
        b::localHandle(M_IDENTIFY, q, 2); // власні піни відповідають одразу
        while (!haveInfo) {
            const uint8_t q2[2] = {uint8_t(dictBuf.size()), uint8_t(dictBuf.size() >> 8)};
            const size_t before = dictBuf.size();
            b::localHandle(M_IDENTIFY, q2, 2);
            if (dictBuf.size() == before) {
                parseDictionary();
                inf.source = Source::Local;
            }
        }
        out = inf;
    }
    return true;
}

uint64_t micros() {
    return b::nowUs();
}

const char* lastError() {
    Guard g;
    static std::string copy;
    copy = err;
    return copy.c_str();
}

bool pinMode(int pin, Mode m, int value) {
    const uint8_t body[3] = {uint8_t(pin), uint8_t(m), uint8_t(value ? 1 : 0)};
    Guard g;
    journalErase(M_PWM, uint8_t(pin));
    journalPut(M_PIN_MODE, uint8_t(pin), body, 3);
    return post(M_PIN_MODE, body, 3);
}

static uint32_t moduleTime(uint64_t at) {
    return uint32_t(int64_t(at) + offset);
}

bool digitalWrite(int pin, int value, uint64_t at) {
    const uint8_t body[2] = {uint8_t(pin), uint8_t(value ? 1 : 0)};
    Guard g;
    auto it = journal.find(uint16_t(M_PIN_MODE << 8 | uint8_t(pin)));
    if (it != journal.end() && it->second.size() == 3 &&
        (it->second[1] == uint8_t(Mode::Output) || it->second[1] == uint8_t(Mode::OpenDrain)))
        it->second[2] = body[1];
    else {
        const uint8_t mb[3] = {uint8_t(pin), uint8_t(Mode::Output), body[1]};
        journalPut(M_PIN_MODE, uint8_t(pin), mb, 3);
    }
    journalErase(M_PWM, uint8_t(pin));
    if (at) {
        uint8_t a[4];
        Writer w(a, 4);
        w.u32(moduleTime(at));
        if (!post(M_AT, a, 4))
            return false;
    }
    return post(M_PIN_WRITE, body, 2);
}

int digitalRead(int pin) {
    const uint8_t pre[1] = {uint8_t(pin)};
    uint8_t out[4];
    const int n = request(M_PIN_READ, pre, 1, nullptr, 0, M_PIN_VALUE, uint8_t(pin), out, sizeof out);
    return n >= 2 ? out[1] : -1;
}

bool watch(int pin, int debounceMs) {
    const uint8_t body[2] = {uint8_t(pin), uint8_t(debounceMs < 0 ? 0 : debounceMs > 255 ? 255 : debounceMs)};
    Guard g;
    if (body[1])
        journalPut(M_PIN_WATCH, uint8_t(pin), body, 2);
    else
        journalErase(M_PIN_WATCH, uint8_t(pin));
    return post(M_PIN_WATCH, body, 2);
}

bool pwm(int pin, uint32_t freq, float duty, uint64_t at) {
    if (duty < 0)
        duty = 0;
    if (duty > 1)
        duty = 1;
    uint8_t body[7];
    Writer w(body, 7);
    w.u8(uint8_t(pin));
    w.u32(freq);
    w.u16(uint16_t(duty * 65535.0f + 0.5f));
    Guard g;
    if (freq) {
        journalErase(M_PIN_MODE, uint8_t(pin));
        journalPut(M_PWM, uint8_t(pin), body, 7);
    } else {
        journalErase(M_PWM, uint8_t(pin));
    }
    if (at) {
        uint8_t a[4];
        Writer wa(a, 4);
        wa.u32(moduleTime(at));
        if (!post(M_AT, a, 4))
            return false;
    }
    return post(M_PWM, body, 7);
}

int adcRead(int pin) {
    const uint8_t pre[1] = {uint8_t(pin)};
    uint8_t out[4];
    const int n = request(M_ADC_READ, pre, 1, nullptr, 0, M_ADC_VALUE, uint8_t(pin), out, sizeof out);
    return n >= 3 ? int(out[1] | out[2] << 8) : -1;
}

bool adcStream(int pin, int periodMs) {
    uint8_t body[3];
    Writer w(body, 3);
    w.u8(uint8_t(pin));
    w.u16(uint16_t(periodMs < 0 ? 0 : periodMs > 65535 ? 65535 : periodMs));
    Guard g;
    if (periodMs > 0)
        journalPut(M_ADC_STREAM, uint8_t(pin), body, 3);
    else
        journalErase(M_ADC_STREAM, uint8_t(pin));
    return post(M_ADC_STREAM, body, 3);
}

bool pollEvent(Event& e) {
    if (!events)
        return false;
    return events->receive(&e);
}

bool i2cBegin(int bus, int sda, int scl, uint32_t freq) {
    uint8_t body[7];
    Writer w(body, 7);
    w.u8(uint8_t(bus));
    w.u8(uint8_t(sda));
    w.u8(uint8_t(scl));
    w.u32(freq);
    Guard g;
    journalPut(M_I2C_SETUP, uint8_t(bus), body, 7);
    return post(M_I2C_SETUP, body, 7);
}

void i2cEnd(int bus) {
    const uint8_t body[7] = {uint8_t(bus), 0, 0, 0, 0, 0, 0};
    Guard g;
    journalErase(M_I2C_SETUP, uint8_t(bus));
    post(M_I2C_SETUP, body, 7);
}

int i2cTransfer(int bus, uint8_t addr, const uint8_t* wr, size_t wn, uint8_t* rd, size_t rn) {
    if (wn > 200 || rn > 200) {
        Guard g;
        err = "i2c transfer too long";
        return -1;
    }
    const uint8_t pre[1] = {uint8_t(bus)};
    uint8_t post_[2 + 200];
    post_[0] = addr;
    post_[1] = uint8_t(rn);
    if (wn)
        memcpy(post_ + 2, wr, wn);
    uint8_t out[MAX_MTU];
    // ключ для ERROR — номер шини (модуль у помилці повертає bus)
    const int n = request(M_I2C_XFER, pre, 1, post_, 2 + wn, M_I2C_RESULT, uint8_t(bus), out, sizeof out);
    if (n < 1)
        return -1;
    if (out[0] == I2C_OK && rd && rn) {
        if (size_t(n - 1) < rn)
            return I2C_NACK_ADDR;
        memcpy(rd, out + 1, rn);
    }
    return out[0];
}

std::vector<uint8_t> i2cScan(int bus) {
    std::vector<uint8_t> found;
    {
        Guard g;
        err.clear();
    }
    for (int a = 0x08; a < 0x78; a++) {
        const int r = i2cTransfer(bus, uint8_t(a), nullptr, 0, nullptr, 0);
        if (r == I2C_NOT_SETUP) {
            Guard g;
            err = "i2c bus not set up";
        }
        if (r < 0 || r == I2C_NOT_SETUP)
            break;
        if (r == I2C_OK)
            found.push_back(uint8_t(a));
    }
    return found;
}

bool uartBegin(int port, int rx, int tx, uint32_t baud, uint8_t cfg) {
    uint8_t body[8];
    Writer w(body, 8);
    w.u8(uint8_t(port));
    w.u8(rx < 0 ? 0xFF : uint8_t(rx));
    w.u8(tx < 0 ? 0xFF : uint8_t(tx));
    w.u32(baud);
    w.u8(cfg);
    Guard g;
    if (port >= 0 && port < 3 && rings[port])
        rings[port]->h = rings[port]->t = rings[port]->n = 0;
    journalPut(M_UART_SETUP, uint8_t(port), body, 8);
    return post(M_UART_SETUP, body, 8);
}

void uartEnd(int port) {
    const uint8_t body[8] = {uint8_t(port), 0xFF, 0xFF, 0, 0, 0, 0, 3};
    Guard g;
    journalErase(M_UART_SETUP, uint8_t(port));
    post(M_UART_SETUP, body, 8);
}

size_t uartWrite(int port, const uint8_t* data, size_t n) {
    size_t done = 0;
    while (done < n) {
        uint8_t body[1 + 200];
        const size_t k = n - done < 200 ? n - done : 200;
        body[0] = uint8_t(port);
        memcpy(body + 1, data + done, k);
        if (!postWait(M_UART_WRITE, body, k + 1))
            break;
        done += k;
    }
    return done;
}

size_t uartAvailable(int port) {
    Guard g;
    return port >= 0 && port < 3 && rings[port] ? rings[port]->n : 0;
}

size_t uartRead(int port, uint8_t* buf, size_t n) {
    Guard g;
    if (port < 0 || port >= 3 || !rings[port])
        return 0;
    Ring& r = *rings[port];
    size_t k = 0;
    while (k < n && r.n) {
        buf[k++] = r.b[r.t];
        r.t = (r.t + 1) % RING;
        r.n--;
    }
    return k;
}

void shutdown() {
    Guard g;
    journal.clear();
    post(M_SHUTDOWN, nullptr, 0);
}

} // namespace ext
} // namespace nilka
