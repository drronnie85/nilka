// Піни розширення: сеанс із модулем extbridge (ESP-NOW), годинник, запити/відповіді, журнал налаштувань; власні піни плати.
// Протокол — docs/ext-protocol.md. Радіо й власні піни — ext_esp.cpp / sim/sim_ext.cpp (ext_backend.h).
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>

#include "config.h"
#include "ext.h"
#include "ext_backend.h"
#include "extlink.h"
#include "prefs.h"
#include "uart.h"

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
constexpr int WAITERS = NILKA_LITE ? 3 : 8; // водночас чекають відповіді; по пів КБ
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

Info inf; // модуль: поточний або (haveInfo == false) останній відомий (prefs "dict")
bool haveInfo = false;
std::string dictBuf;
Info localInf; // власні піни плати
std::string localDict;

// Відкриті шини й порти (0 — модуль, 1 — плата): піни з LOCAL або -1
struct Port {
    bool used = false;
    int p[3] = {-1, -1, -1};
    bool on(int id) const { return used && (p[0] == id || p[1] == id || p[2] == id); }
};
constexpr int BUSES = 2, UARTS = 3;
Port i2cs[2][BUSES], spis[2][BUSES], uarts[2][UARTS];

struct Waiter {
    bool used = false;
    bool done = false;
    bool failed = false;
    bool local = false;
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
uint32_t activity = 0; // LinkStats::activity
uint8_t clockTag = 0;
uint64_t clockT0 = 0;

os::Queue* events = nullptr;

// Збірач захопленого OOK-кадру (багато частин; одне захоплення за раз)
struct PulseCap {
    bool active = false, done = false, failed = false;
    int pin = -1;
    uint16_t total = 0, got = 0;
    uint8_t first = 0;
    uint8_t msg = 0;         // запит: M_PULSE_CAPTURE чи M_PULSE_IN
    uint16_t* out = nullptr; // тривалості: 16 біт (CAPTURE)
    uint32_t* out32 = nullptr; // чи 32 (IN)
    size_t cap = 0;
} pcap;
os::Signal* pulseSig = nullptr;

struct Ring {
    uint8_t b[RING];
    size_t h = 0, t = 0, n = 0;
};
Ring* rings[2][UARTS] = {};

// ключ: LOCAL-ознака << 8 | id << 8 | pin/bus/port; модуль — повторюється після перепідключення
std::map<uint32_t, std::vector<uint8_t>> journal;

uint32_t jkey(uint8_t id, int n) {
    return uint32_t(n & LOCAL) << 8 | uint32_t(id) << 8 | uint8_t(n);
}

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

void onMessage(bool local, uint8_t id, const uint8_t* body, size_t len);

void linkDeliver(void*, uint8_t id, const uint8_t* body, size_t len) {
    onMessage(false, id, body, len);
}

bool localReply(uint8_t id, const uint8_t* body, size_t len) {
    onMessage(true, id, body, len);
    return true;
}

void needLocal();

// Надіслати повідомлення (під Guard); target — пін/шина/порт: LOCAL — власні піни. false — немає зв'язку.
bool post(int target, uint8_t id, const void* body, size_t n) {
    if (target & LOCAL)
        needLocal();
    if (!started) {
        err = "module not connected";
        return false;
    }
    if (target & LOCAL) {
        if (!b::localSupported()) {
            err = "no such pins on this board";
            return false;
        }
        b::localHandle(id, static_cast<const uint8_t*>(body), n);
        poke();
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
    activity++;
    poke();
    return true;
}

// Надіслати, чекаючи місця в черзі (великі записи UART). Не під Guard.
bool postWait(int target, uint8_t id, const void* body, size_t n) {
    for (int i = 0; i < 150; i++) {
        {
            Guard g;
            if ((target & LOCAL) || (st == State::Connected && link && link->room() >= n))
                return post(target, id, body, n);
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

void journalPut(uint8_t id, int key, const void* body, size_t n) {
    const uint8_t* p = static_cast<const uint8_t*>(body);
    journal[jkey(id, key)] = std::vector<uint8_t>(p, p + n);
}

void journalErase(uint8_t id, int key) {
    journal.erase(jkey(id, key));
}

// Запит з відповіддю: тіло = pre + tag + post. Повертає довжину відповіді (без тегу) або -1.
int request(uint8_t id, const uint8_t* pre, size_t preN, const uint8_t* post_, size_t postN, uint8_t replyId,
            int key, uint8_t* out, size_t outCap) {
    int slot = -1;
    {
        Guard g;
        if (key & LOCAL)
            needLocal();
        if (!started) {
            err = "module not connected";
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
        w.key = uint8_t(key);
        w.local = (key & LOCAL) != 0;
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
        if (!post(key, id, body, n)) {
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

uint64_t hostTime(bool local, uint32_t m32) {
    const int64_t off = local ? 0 : offset;
    const int64_t guess = int64_t(b::nowUs()) + off; // мкс модуля зараз
    const int64_t full = guess + int32_t(m32 - uint32_t(guess));
    return uint64_t(full - off);
}

void pushEvent(Event::Type t, bool local, uint8_t pin, uint16_t v, uint32_t m32) {
    Event e{t, int16_t(local ? pin | LOCAL : pin), v, hostTime(local, m32)};
    events->send(&e);
}

Info parseDictionary(const std::string& dictBuf) {
    Info i;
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
        else if (k == "spi")
            i.spi = atoi(v.c_str());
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
                    i.pins.push_back({g, caps, ""});
                } else {
                    for (auto& pin : i.pins)
                        if (pin.gpio == g)
                            pin.name = rest;
                }
            }
        }
    }
    return i;
}

void replayJournal() {
    for (auto& kv : journal)
        if (!(kv.first & uint32_t(LOCAL) << 8))
            post(0, uint8_t(kv.first >> 8), kv.second.data(), kv.second.size());
}

// Повідомлення від модуля / власних пінів (під Guard).
void onMessage(bool local, uint8_t id, const uint8_t* body, size_t len) {
    Reader r(body, len);
    if (!local) {
        lastHeard = os::millis();
        if (id != M_CLOCK_R && id != M_IDENTIFY_R)
            activity++;
    }
    switch (id) {
    case M_IDENTIFY_R: {
        const uint16_t off = r.u16(), total = r.u16();
        std::string& dict = local ? localDict : dictBuf;
        if (!r.ok || off != dict.size())
            break;
        dict.append(reinterpret_cast<const char*>(body + 4), len - 4);
        if (local)
            break; // begin() дочитує сам і розбирає
        if (dictBuf.size() < total && len > 4) {
            uint8_t q[2] = {uint8_t(dictBuf.size()), uint8_t(dictBuf.size() >> 8)};
            link->send(M_IDENTIFY, q, 2);
        } else {
            inf = parseDictionary(dictBuf);
            haveInfo = true;
            if (dictBuf != prefs::getString(NS, "dict"))
                prefs::putString(NS, "dict", dictBuf); // перелік пінів — і коли модуль не на зв'язку
            st = State::Connected;
            err.clear(); // «module not connected» з часу без зв'язку вже неправда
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
    case M_I2C_RESULT:
    case M_SPI_RESULT: {
        const uint8_t tag = r.u8();
        for (int i = 0; i < WAITERS; i++) {
            Waiter& w = waiters[i];
            if (w.used && !w.done && w.local == local && w.id == id && w.tag == tag) {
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
            pushEvent(Event::PinChange, local, pin, v, clk);
        break;
    }
    case M_ADC_REPORT: {
        const uint8_t pin = r.u8();
        const uint32_t clk = r.u32();
        const uint16_t mv = r.u16();
        if (r.ok)
            pushEvent(Event::Adc, local, pin, mv, clk);
        break;
    }
    case M_UART_DATA: {
        const uint8_t port = r.u8();
        if (!r.ok || port >= UARTS)
            break;
        Ring*& ring = rings[local][port];
        if (!ring)
            ring = new Ring;
        Ring& g = *ring;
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
    case M_PULSE_REPORT:
    case M_PULSE_IN_R: {
        const bool wide = id == M_PULSE_IN_R;
        const uint8_t pin = r.u8();
        const uint16_t off = r.u16(), total = r.u16();
        const uint8_t first = r.u8();
        if (!r.ok)
            break;
        if (pcap.active && !pcap.done && pcap.pin == (local ? (pin | LOCAL) : pin) && off == pcap.got && wide == (pcap.out32 != nullptr)) {
            if (off == 0) {
                pcap.total = total;
                pcap.first = first;
                pcap.got = 0;
            }
            while (r.left() >= (wide ? 4u : 2u) && pcap.got < pcap.cap) {
                if (wide)
                    pcap.out32[pcap.got] = r.u32();
                else
                    pcap.out[pcap.got] = r.u16();
                pcap.got++;
            }
            if (total == 0 || pcap.got >= pcap.total || pcap.got >= pcap.cap) {
                pcap.done = true;
                pulseSig->give();
            }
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
            if (w.used && !w.done && w.local == local && w.req == msg && w.key == arg) {
                w.done = w.failed = true;
                waitSig[i]->give();
                break;
            }
        }
        // Модуль зі старою прошивкою не знає M_PULSE_IN: відмова без піна
        if (pcap.active && !pcap.done && msg == pcap.msg && local == ((pcap.pin & LOCAL) != 0) &&
            (arg == (pcap.pin & 0xFF) || (code == E_UNSUPPORTED && arg == 0))) {
            pcap.failed = true; // відмова модуля — не чекати тайм-ауту
            pulseSig->give();
        }
        break;
    }
    default:
        break;
    }
}

// ------------------------------------------------------------------ радіо / сеанс (таск "ext")
bool wantRadio() {
    return st == State::Pairing || (en && isPaired);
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
    if (b::localSupported())
        b::localPoll();
    // радіо
    const bool want = wantRadio();
    if (want != radioOn) {
        if (want) {
            if (!link) // ~6 КБ: лише для модуля
                link = new Link(MAX_MTU, 40, linkSend, linkDeliver, nullptr);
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

bool localBusy() {
    return !journal.empty() && (journal.rbegin()->first & uint32_t(LOCAL) << 8); // ключі LOCAL — найбільші
}

// Без PSRAM: власні піни піднімаються з першим зверненням і зникають, коли кілька секунд нікому не потрібні (~12 КБ RAM)
uint32_t localUsed = 0;
constexpr uint32_t LOCAL_IDLE_MS = 3000;

bool unused() {
    if (!NILKA_LITE || !b::localSupported() || radioOn || wantRadio() || pcap.active || !journal.empty() /* налаштовані піни, шини, порти */ || b::localPulsing() ||
        os::millis() - localUsed < LOCAL_IDLE_MS)
        return false;
    for (int i = 0; i < WAITERS; i++)
        if (waiters[i].used)
            return false;
    return true;
}

void taskFn(void*) {
    for (;;) {
        int idle;
        {
            Guard g;
            tick();
            if (unused()) {
                b::localStop();
                delete link;
                link = nullptr;
                os::reallocLarge(waiters, 0);
                waiters = nullptr;
                started = false;
                return;
            }
            // радіо — скільки дозволяє лінк (кадр чи нова команда будять раніше); інакше — рідко. Власні піни в роботі —
            // кожну 1 мс: стеження, розклад, прийом UART
            idle = localBusy() || b::localPulsing() ? 1 : !radioOn ? 50 : welcomed ? link->waitMs(os::millis()) : 10;
        }
        wake->wait(idle);
    }
}

void ensureStarted() {
    if (started)
        return;
    started = true;
    if (!wake) {
        wake = new os::Signal;
        for (auto& s : waitSig)
            s = new os::Signal;
        events = new os::Queue(sizeof(Event), NILKA_LITE ? 16 : 64);
        pulseSig = new os::Signal;
    }
    waiters = new (os::reallocLarge(nullptr, sizeof(Waiter) * WAITERS)) Waiter[WAITERS];
    {
        os::NoAppTag clean; // спільна служба — не від імені застосунку, що перший її торкнувся
        os::startTask("ext", taskFn, nullptr, NILKA_STACK(6144, 3584), 4, 0, true);
    }
}

// Перелік власних пінів — раз: вони відповідають одразу
void startLocal() {
    b::localStart(localReply);
    if (!localInf.pins.empty())
        return; // перелік сталий
    for (size_t before = 1; before != localDict.size();) {
        before = localDict.size();
        const uint8_t q[2] = {uint8_t(before), uint8_t(before >> 8)};
        b::localHandle(M_IDENTIFY, q, 2);
    }
    localInf = parseDictionary(localDict);
    std::string().swap(localDict);
}

// Власні піни знадобились (під Guard)
void needLocal() {
    if (!b::localSupported())
        return;
    localUsed = os::millis();
    if (started)
        return;
    startLocal();
    ensureStarted();
}

const Info& side(bool local) {
    return local ? localInf : inf;
}

// Чим зайнятий пін (під Guard)
std::string usedBy(int id) {
    for (const Port& p : uarts[(id & LOCAL) != 0])
        if (p.on(id))
            return "uart";
    for (const Port& p : i2cs[(id & LOCAL) != 0])
        if (p.on(id))
            return "i2c";
    for (const Port& p : spis[(id & LOCAL) != 0])
        if (p.on(id))
            return "spi";
    if ((id & LOCAL) && uart::usesPin(id & 0xFF))
        return "uart"; // Lua serial
    if (journal.count(jkey(M_PWM, id)))
        return "pwm";
    for (uint8_t m : {M_PIN_MODE, M_PIN_WATCH, M_ADC_STREAM})
        if (journal.count(jkey(m, id)))
            return "gpio";
    return "";
}

// Шина/порт для пінів a, b, c (-1 — немає; під Guard): та, що вже на котромусь із них, або перша вільна з limit. -1 — помилка (err)
int allocate(Port* table, int limit, int a, int b, int c, const char* what) {
    const int want[3] = {a, b, c};
    const int first = a >= 0 ? a : b >= 0 ? b : c;
    const bool local = (first & LOCAL) != 0;
    bool good = first >= 0;
    for (int i = 0; i < 3; i++)
        for (int k = i + 1; k < 3; k++)
            if (want[i] >= 0 && want[k] >= 0 && (want[i] == want[k] || (want[i] & LOCAL) != (want[k] & LOCAL)))
                good = false;
    if (!good) {
        err = "pins must differ and be on the same device";
        return -1;
    }
    if (!local && st != State::Connected) {
        err = "module not connected";
        return -1;
    }
    int n = -1;
    for (int i = 0; i < limit && n < 0; i++)
        for (int k = 0; k < 3; k++)
            if (table[i].used && want[k] >= 0 && table[i].p[k] == want[k])
                n = i;
    const Port old = n >= 0 ? table[n] : Port{};
    if (n >= 0)
        table[n].used = false; // свої піни — не «зайняті»
    for (int id : want) {
        const std::string u = id >= 0 ? usedBy(id) : "";
        if (u == "uart" || u == "i2c" || u == "spi") {
            err = pinName(id) + " is busy (" + u + ")";
            if (n >= 0)
                table[n] = old;
            return -1;
        }
    }
    for (int i = 0; i < limit && n < 0; i++)
        if (!table[i].used)
            n = i;
    if (n < 0) {
        err = std::string("no free ") + what;
        return -1;
    }
    table[n].used = true;
    memcpy(table[n].p, want, sizeof want);
    return local ? n | LOCAL : n;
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
    const std::string dict = prefs::getString(NS, "dict");
    if (isPaired && !dict.empty())
        inf = parseDictionary(dict);
    if (hasLocal() && !NILKA_LITE)
        startLocal();
    if ((hasLocal() && !NILKA_LITE) || (!NILKA_LITE && en && isPaired)) // інакше — коли увімкнуть чи сполучать
        ensureStarted();
}

void setEnabled(bool on) {
    if (!os::requireRoot("ext enable"))
        return;
    Guard g;
    en = on;
    prefs::putString(NS, "enabled", on ? "1" : "0");
    if (!on && st == State::Pairing)
        st = State::Off;
    if (on && isPaired)
        ensureStarted();
    poke();
}

bool enabled() {
    Guard g;
    return en;
}

State state() {
    return st;
}

bool ready(int id) {
    return (id & LOCAL) ? hasLocal() : st == State::Connected;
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
    prefs::remove(NS, "dict");
    inf = Info{};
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
    s.activity = activity;
    s.rttUs = bestRtt;
    s.channel = radioOn ? b::radioChannel() : 0;
    return s;
}

bool info(Info& out) {
    Guard g;
    if (st != State::Connected || !haveInfo)
        return false;
    out = inf;
    return true;
}

std::string pinName(int id) {
    if (id < 0)
        return "";
    Guard g;
    if (id & LOCAL) {
        for (const Pin& p : localInf.pins)
            if (p.gpio == (id & 0xFF) && !p.name.empty())
                return p.name;
        return "GPIO" + std::to_string(id & 0xFF);
    }
    return "EXT " + std::to_string(id);
}

int pinByName(const std::string& name) {
    std::string s; // без пробілів, великими
    for (char c : name)
        if (c != ' ' && c != '\t')
            s += char(toupper(uint8_t(c)));
    if (s.empty())
        return -1;
    Guard g;
    needLocal();
    for (bool local : {true, false})
        for (const Pin& p : side(local).pins)
            if (!p.name.empty() && p.name == s)
                return local ? p.gpio | LOCAL : p.gpio;
    const size_t skip = s.compare(0, 3, "EXT") == 0 ? 3 : 0;
    if (s.size() == skip || s.size() > skip + 2 || s.find_first_not_of("0123456789", skip) != std::string::npos)
        return -1;
    const int n = atoi(s.c_str() + skip);
    if (inf.pins.empty())
        return n; // переліку ще немає — скаже модуль
    for (const Pin& p : inf.pins)
        if (p.gpio == n)
            return n;
    return -1;
}

std::vector<PinInfo> pins(uint8_t need) {
    std::vector<PinInfo> out;
    Guard g;
    needLocal();
    for (bool local : {true, false})
        for (const Pin& p : side(local).pins) {
            if ((p.caps & need) != need)
                continue;
            PinInfo i;
            i.id = local ? p.gpio | LOCAL : p.gpio;
            i.caps = p.caps;
            i.name = i.label = pinName(i.id);
            if (!local && !p.name.empty())
                i.label += " " + p.name;
            i.used = usedBy(i.id);
            i.online = local || st == State::Connected;
            out.push_back(i);
        }
    return out;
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
    journalErase(M_PWM, pin);
    journalPut(M_PIN_MODE, pin, body, 3);
    return post(pin, M_PIN_MODE, body, 3);
}

static uint32_t moduleTime(int pin, uint64_t at) {
    return uint32_t(int64_t(at) + ((pin & LOCAL) ? 0 : offset));
}

bool digitalWrite(int pin, int value, uint64_t at) {
    const uint8_t body[2] = {uint8_t(pin), uint8_t(value ? 1 : 0)};
    Guard g;
    auto it = journal.find(jkey(M_PIN_MODE, pin));
    if (it != journal.end() && it->second.size() == 3 &&
        (it->second[1] == uint8_t(Mode::Output) || it->second[1] == uint8_t(Mode::OpenDrain)))
        it->second[2] = body[1];
    else {
        const uint8_t mb[3] = {uint8_t(pin), uint8_t(Mode::Output), body[1]};
        journalPut(M_PIN_MODE, pin, mb, 3);
    }
    journalErase(M_PWM, pin);
    if (at) {
        uint8_t a[4];
        Writer w(a, 4);
        w.u32(moduleTime(pin, at));
        if (!post(pin, M_AT, a, 4))
            return false;
    }
    return post(pin, M_PIN_WRITE, body, 2);
}

int digitalRead(int pin) {
    const uint8_t pre[1] = {uint8_t(pin)};
    uint8_t out[4];
    const int n = request(M_PIN_READ, pre, 1, nullptr, 0, M_PIN_VALUE, pin, out, sizeof out);
    return n >= 2 ? out[1] : -1;
}

bool watch(int pin, int debounceMs) {
    const uint8_t body[2] = {uint8_t(pin), uint8_t(debounceMs < 0 ? 0 : debounceMs > 255 ? 255 : debounceMs)};
    Guard g;
    if (body[1])
        journalPut(M_PIN_WATCH, pin, body, 2);
    else
        journalErase(M_PIN_WATCH, pin);
    return post(pin, M_PIN_WATCH, body, 2);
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
        journalErase(M_PIN_MODE, pin);
        journalPut(M_PWM, pin, body, 7);
    } else {
        journalErase(M_PWM, pin);
    }
    if (at) {
        uint8_t a[4];
        Writer wa(a, 4);
        wa.u32(moduleTime(pin, at));
        if (!post(pin, M_AT, a, 4))
            return false;
    }
    return post(pin, M_PWM, body, 7);
}

int adcRead(int pin) {
    const uint8_t pre[1] = {uint8_t(pin)};
    uint8_t out[4];
    const int n = request(M_ADC_READ, pre, 1, nullptr, 0, M_ADC_VALUE, pin, out, sizeof out);
    return n >= 3 ? int(out[1] | out[2] << 8) : -1;
}

bool adcStream(int pin, int periodMs) {
    uint8_t body[3];
    Writer w(body, 3);
    w.u8(uint8_t(pin));
    w.u16(uint16_t(periodMs < 0 ? 0 : periodMs > 65535 ? 65535 : periodMs));
    Guard g;
    if (periodMs > 0)
        journalPut(M_ADC_STREAM, pin, body, 3);
    else
        journalErase(M_ADC_STREAM, pin);
    return post(pin, M_ADC_STREAM, body, 3);
}

bool pollEvent(Event& e) {
    if (!events)
        return false;
    return events->receive(&e);
}

int i2cOpen(int sda, int scl, uint32_t freq) {
    Guard g;
    const bool local = (sda & LOCAL) != 0;
    const int bus = sda < 0 || scl < 0 ? -1 : allocate(i2cs[local], std::min(BUSES, side(local).i2c), sda, scl, -1, "I2C bus");
    if (bus < 0)
        return -1;
    uint8_t body[7];
    Writer w(body, 7);
    w.u8(uint8_t(bus));
    w.u8(uint8_t(sda));
    w.u8(uint8_t(scl));
    w.u32(freq);
    journalPut(M_I2C_SETUP, bus, body, 7);
    return post(bus, M_I2C_SETUP, body, 7) ? bus : -1;
}

void i2cEnd(int bus) {
    const uint8_t body[7] = {uint8_t(bus), 0, 0, 0, 0, 0, 0};
    if (bus < 0 || (bus & 0xFF) >= BUSES)
        return;
    Guard g;
    i2cs[(bus & LOCAL) != 0][bus & 0xFF] = Port{};
    journalErase(M_I2C_SETUP, bus);
    post(bus, M_I2C_SETUP, body, 7);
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
    const int n = request(M_I2C_XFER, pre, 1, post_, 2 + wn, M_I2C_RESULT, bus, out, sizeof out);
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

int spiOpen(int sck, int miso, int mosi, uint32_t freq, int mode) {
    Guard g;
    if (sck < 0 || (miso < 0 && mosi < 0) || freq < SPI_MIN_HZ || mode < 0 || mode > 3) {
        err = "bad SPI settings";
        return -1;
    }
    const bool local = (sck & LOCAL) != 0;
    const int bus = allocate(spis[local], std::min(BUSES, side(local).spi), sck, miso, mosi, "SPI bus");
    if (bus < 0)
        return -1;
    uint8_t body[9];
    Writer w(body, sizeof body);
    w.u8(uint8_t(bus));
    w.u8(uint8_t(sck));
    w.u8(miso < 0 ? 0xFF : uint8_t(miso));
    w.u8(mosi < 0 ? 0xFF : uint8_t(mosi));
    w.u32(freq);
    w.u8(uint8_t(mode));
    journalPut(M_SPI_SETUP, bus, body, w.n);
    return post(bus, M_SPI_SETUP, body, w.n) ? bus : -1;
}

void spiEnd(int bus) {
    const uint8_t body[9] = {uint8_t(bus)};
    if (bus < 0 || (bus & 0xFF) >= BUSES)
        return;
    Guard g;
    spis[(bus & LOCAL) != 0][bus & 0xFF] = Port{};
    journalErase(M_SPI_SETUP, bus);
    post(bus, M_SPI_SETUP, body, sizeof body);
}

// Довгий обмін — кілька повідомлень з опущеним CS: чужі не повинні вклинитись
static os::RecursiveMutex& spiLock() {
    static os::RecursiveMutex m;
    return m;
}

struct SpiGuard {
    SpiGuard() { spiLock().lock(); }
    ~SpiGuard() { spiLock().unlock(); }
};

int spiSequence(int bus, const uint8_t* ops, size_t n, uint8_t* rd, size_t cap) {
    size_t nread = 0;
    if (bus < 0 || !spiValid(ops, n, &nread) || nread > cap) {
        Guard g;
        err = bus < 0 ? "no SPI bus" : "bad SPI steps or too long";
        return -1;
    }
    SpiGuard lock;
    Reader r(ops, n);
    SpiStep s;
    while (spiNext(r, s)) { // CS після перепідключення модуля — знову вихід з рівнем 1
        if (s.op != SO_SELECT)
            continue;
        const int cs = s.pin | (bus & LOCAL);
        Guard g;
        auto it = journal.find(jkey(M_PIN_MODE, cs));
        if ((it == journal.end() || it->second[1] != uint8_t(Mode::Output)) && !pinMode(cs, Mode::Output, 1))
            return -1;
    }
    const uint8_t pre[1] = {uint8_t(bus)};
    uint8_t out[MAX_MTU];
    const int got = request(M_SPI_XFER, pre, 1, ops, n, M_SPI_RESULT, bus, out, sizeof out);
    if (got < 1)
        return -1;
    if (out[0] != SPI_OK) {
        Guard g;
        err = out[0] == SPI_NOT_SETUP ? "spi bus not set up"
              : out[0] == SPI_BAD_PIN ? "spi: bad or busy pin"
              : out[0] == SPI_TIMEOUT ? "spi: wait timeout"
                                      : "spi: bad steps";
        return -1;
    }
    if (nread)
        memcpy(rd, out + 1, nread);
    return int(nread);
}

bool spiTransfer(int bus, int cs, const uint8_t* wr, uint8_t* rd, size_t n) {
    if (bus < 0 || cs < 0 || (cs & LOCAL) != (bus & LOCAL)) {
        Guard g;
        err = bus < 0 ? "no SPI bus" : "CS must be on the same device";
        return false;
    }
    SpiGuard lock;
    for (size_t i = 0; i < n;) {
        const size_t k = std::min<size_t>(n - i, 200);
        uint8_t ops[SPI_MAX_OPS];
        Writer w(ops, sizeof ops);
        if (i == 0) {
            w.u8(SO_SELECT);
            w.u8(uint8_t(cs));
        }
        w.u8(!wr ? SO_READ : rd ? SO_XFER : SO_WRITE);
        w.u8(uint8_t(k));
        if (wr)
            w.bytes(wr + i, k);
        if (i + k == n)
            w.u8(SO_DESELECT);
        uint8_t in[200];
        if (spiSequence(bus, ops, w.n, in, sizeof in) < 0) {
            const std::string why = lastError();
            const uint8_t off[1] = {SO_DESELECT};
            if (i)
                spiSequence(bus, off, 1, nullptr, 0);
            Guard g;
            err = why;
            return false;
        }
        if (rd)
            memcpy(rd + i, in, k);
        i += k;
    }
    return true;
}

bool pulseSend(int pin, const uint16_t* durs, size_t n, bool firstHigh, int repeat, int gapUs, int carrierHz, int duty) {
    if (n == 0 || n > PULSE_MAX_SEND) {
        Guard g;
        err = n == 0 ? "no pulses" : "too many pulses for one frame";
        return false;
    }
    static os::RecursiveMutex one; // тривалості йдуть кількома повідомленнями в спільний буфер
    struct Hold {
        Hold() { one.lock(); }
        ~Hold() { one.unlock(); }
    } hold;
    uint8_t body[MAX_MTU];
    for (size_t i = 0; i < n;) {
        Writer w(body, sizeof body);
        w.u16(uint16_t(i));
        for (size_t k = 0; k < PULSE_LOAD_CHUNK && i < n; k++)
            w.u16(durs[i++]);
        if (!postWait(pin, M_PULSE_LOAD, body, w.n))
            return false;
    }
    Writer w(body, sizeof body);
    w.u8(uint8_t(pin));
    w.u8(firstHigh ? 1 : 0);
    w.u16(uint16_t(n));
    w.u16(uint16_t(repeat < 1 ? 1 : repeat > 65535 ? 65535 : repeat));
    w.u32(uint32_t(gapUs < 0 ? 0 : gapUs));
    w.u32(uint32_t(carrierHz < 0 ? 0 : carrierHz));
    w.u8(uint8_t(duty < 1 ? 1 : duty > 100 ? 100 : duty));
    return postWait(pin, M_PULSE_SEND, body, w.n);
}

// Спільне для захоплень: запит, чекання звіту (розбирає onMessage), скасування. body[0] — пін
static int capture(int pin, uint8_t msg, const uint8_t* body, size_t n, uint16_t* out, uint32_t* out32, size_t cap, int* firstLevel,
                   uint32_t timeoutMs) {
    {
        Guard g;
        if (pin & LOCAL)
            needLocal();
        if (!started) {
            err = "module not connected";
            return -1;
        }
        if (pcap.active) {
            err = "busy";
            return -1;
        }
        pcap = PulseCap{};
        pcap.active = true;
        pcap.pin = pin;
        pcap.msg = msg;
        pcap.out = out;
        pcap.out32 = out32;
        pcap.cap = cap;
        while (pulseSig->wait(0)) {
        }
        if (!post(pin, msg, body, n)) {
            pcap.active = false;
            return -1;
        }
    }
    const bool got = pulseSig->wait(timeoutMs + 2000);
    Guard g;
    int r = -1;
    if (got && pcap.done) {
        if (firstLevel)
            *firstLevel = pcap.first;
        r = int(pcap.got);
    } else if (!pcap.failed) { // при відмові err уже — текст помилки модуля
        err = "no reply";
        const uint8_t b[1] = {uint8_t(pin)};
        post(pin, M_PULSE_STOP, b, 1);
    }
    pcap.active = false;
    return r;
}

int pulseCapture(int pin, uint16_t* out, size_t cap, int* firstLevel, int idleGapUs, int minUs, int timeoutMs, int maxEdges) {
    const auto u16 = [](int v, int dflt) { return uint16_t(v <= 0 ? dflt : v > 65535 ? 65535 : v); };
    const uint16_t tmo = u16(timeoutMs, 5000);
    uint8_t body[9];
    Writer w(body, sizeof body);
    w.u8(uint8_t(pin));
    w.u16(u16(idleGapUs, 5000));
    w.u16(u16(minUs, 0));
    w.u16(tmo);
    w.u16(u16(maxEdges, 512));
    return capture(pin, M_PULSE_CAPTURE, body, w.n, out, nullptr, cap, firstLevel, tmo);
}

int pulseIn(int pin, int level, uint32_t* out, size_t count, int* firstLevel, int timeoutMs, int trigger) {
    if (count == 0 || count > PULSE_IN_MAX || (trigger >= 0 && (trigger == pin || (trigger & LOCAL) != (pin & LOCAL)))) {
        Guard g;
        err = count == 0 || count > PULSE_IN_MAX ? "count: 1..200" : trigger == pin ? "trigger: same pin" : "trigger: pin is on another device";
        return -1;
    }
    const uint16_t tmo = uint16_t(timeoutMs <= 0 ? 1000 : timeoutMs > 65535 ? 65535 : timeoutMs);
    uint8_t body[7];
    Writer w(body, sizeof body);
    w.u8(uint8_t(pin));
    w.u8(uint8_t(level < 0 ? 2 : level != 0));
    w.u16(uint16_t(count));
    w.u16(tmo);
    w.u8(trigger < 0 ? 0xFF : uint8_t(trigger));
    return capture(pin, M_PULSE_IN, body, w.n, nullptr, out, count, firstLevel, tmo);
}

int uartOpen(int rx, int tx, uint32_t baud, uint8_t cfg) {
    Guard g;
    const bool local = ((rx >= 0 ? rx : tx) & LOCAL) != 0;
    const int port = allocate(uarts[local], std::min(UARTS, side(local).uart), rx, tx, -1, "UART");
    if (port < 0)
        return -1;
    uint8_t body[8];
    Writer w(body, 8);
    w.u8(uint8_t(port));
    w.u8(rx < 0 ? 0xFF : uint8_t(rx));
    w.u8(tx < 0 ? 0xFF : uint8_t(tx));
    w.u32(baud);
    w.u8(cfg);
    if (Ring* q = rings[local][port & 0xFF])
        q->h = q->t = q->n = 0;
    journalPut(M_UART_SETUP, port, body, 8);
    return post(port, M_UART_SETUP, body, 8) ? port : -1;
}

void uartEnd(int port) {
    const uint8_t body[8] = {uint8_t(port), 0xFF, 0xFF, 0, 0, 0, 0, 3};
    if (port < 0 || (port & 0xFF) >= UARTS)
        return;
    Guard g;
    uarts[(port & LOCAL) != 0][port & 0xFF] = Port{};
    journalErase(M_UART_SETUP, port);
    post(port, M_UART_SETUP, body, 8);
}

size_t uartWrite(int port, const uint8_t* data, size_t n) {
    size_t done = 0;
    while (done < n) {
        uint8_t body[1 + 200];
        const size_t k = n - done < 200 ? n - done : 200;
        body[0] = uint8_t(port);
        memcpy(body + 1, data + done, k);
        if (!postWait(port, M_UART_WRITE, body, k + 1))
            break;
        done += k;
    }
    return done;
}

static Ring* ringOf(int port) {
    return port >= 0 && (port & 0xFF) < UARTS ? rings[(port & LOCAL) != 0][port & 0xFF] : nullptr;
}

size_t uartAvailable(int port) {
    Guard g;
    const Ring* q = ringOf(port);
    return q ? q->n : 0;
}

size_t uartRead(int port, uint8_t* buf, size_t n) {
    Guard g;
    Ring* q = ringOf(port);
    if (!q)
        return 0;
    Ring& r = *q;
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
    for (auto& t : i2cs)
        for (Port& p : t)
            p = Port{};
    for (auto& t : spis)
        for (Port& p : t)
            p = Port{};
    for (auto& t : uarts)
        for (Port& p : t)
            p = Port{};
    if (hasLocal())
        post(LOCAL, M_SHUTDOWN, nullptr, 0);
    if (st == State::Connected)
        post(0, M_SHUTDOWN, nullptr, 0);
}

} // namespace ext
} // namespace nilka
