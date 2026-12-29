#ifdef NILKA_SIM
// Симулятор nilka::ext: вигаданий модуль extbridge «в ефірі» — той самий протокол і Link, що й справжній.
// Модуль відповідає на сполучення одразу (наче натиснули BOOT), приймає будь-який сеанс.
// «Залізо»: піни 0..9; 9 — кнопка (перемикається раз на 3 с); 8 читає те, що записано в 7 (перемичка);
// АЦП 0..3 — синусоїди; I2C шина 0: 0x76 (BME280: регістр 0xD0 = 0x60, інші — номер регістра) і 0x3C (приймає все);
// SPI шина 0: CS на 6 — CC1101 (лише PARTNUM/VERSION), інші CS — прийняте = передане; SO_WAIT справджується одразу;
// UART 0/1 — відлуння великими літерами; RX на піні 5 — вигаданий GPS (NMEA раз на секунду).
// Власні піни (профіль lilka, NILKA_EXT_PINS) — той самий вигаданий виконавець без ефіру; GPS — на P4 (GPIO47).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <random>
#include <string>
#include <vector>

#include "../config.h"
#include "../ext_backend.h"
#include "extlink.h"

namespace nilka {
namespace uart {
std::string gga(uint32_t ms);
}
namespace ext {
namespace backend {

using namespace extp;

namespace {
const auto t0 = std::chrono::steady_clock::now();
const uint8_t HOST_MAC[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
const uint8_t MOD_MAC[6] = {0x02, 0x51, 0x4D, 0x00, 0x00, 0x01};

os::Signal* wakeSig = nullptr;
bool up = false;
std::deque<Rx> toHost;
uint32_t ms() {
    return uint32_t(nowUs() / 1000);
}

// ------------------------------------------------------------------ вигаданий модуль
struct FakeModule {
    Link link{MAX_MTU, 40, sendCb, deliverCb, this};
    ReplyFn own = nullptr; // власні піни плати: відповіді — напряму
    std::vector<uint8_t> gpios{0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    uint8_t gpsPin = 5;
    bool gps[2] = {};
    uint32_t gpsNext = 0;
    bool session = false;
    bool dataSeen = false;
    uint8_t sess = 0;
    uint32_t lastRx = 0;

    struct P {
        uint8_t mode = PM_INPUT, level = 0;
        bool watching = false;
        uint8_t stable = 0;
        uint32_t freq = 0;
        uint16_t duty = 0, adcPeriod = 0;
        uint32_t adcNext = 0;
    } pins[64];
    bool i2cOn = false, spiOn = false;
    int spiCs = -1;
    bool pulseCap = false;
    bool pulseIn = false, pulseTrig = false; // M_PULSE_IN
    uint8_t pulseWant = 2;
    uint16_t pulseCount = 0;
    uint32_t pulseAt = 0;
    uint8_t pulsePin = 0;
    std::vector<uint16_t> pulseBuf; // LOAD
    static inline std::vector<uint16_t> pulseSent; // надіслане — «приймач навпроти»: його й віддає наступне захоплення
    static inline uint8_t pulseFirst = 1;
    uint8_t spiReg = 0; // CC1101: перший байт під CS
    bool spiFirst = false;
    bool uartOn[2] = {};
    std::string uartOut[2];
    struct Timed {
        uint32_t at;
        uint8_t msg, pin, value;
    };
    std::deque<Timed> timed;
    uint32_t pendingAt = 0;
    bool havePendingAt = false;
    std::string dict = "nilka-ext 1\nfw=sim\nchip=sim\nmac=02:51:4D:00:00:01\nclock=1000000\nmtu=250\ni2c=1\nspi=1\nuart=2\n"
                       "pins=0:ioap 1:ioap 2:ioap 3:ioap 4:iop 5:iop 6:iop 7:iop 8:io 9:i\n";

    static void sendCb(void*, const uint8_t* f, size_t n) {
        Rx rx;
        memcpy(rx.mac, MOD_MAC, 6);
        rx.len = uint8_t(n);
        memcpy(rx.data, f, n);
        toHost.push_back(rx);
        if (wakeSig)
            wakeSig->give();
    }
    static void deliverCb(void* c, uint8_t id, const uint8_t* b, size_t n) {
        static_cast<FakeModule*>(c)->handle(id, b, n);
    }

    uint32_t clock32() const {
        return uint32_t(nowUs());
    }
    uint8_t read(uint8_t g) const {
        if (g == 9)
            return (ms() / 3000) % 2;
        if (g == 8)
            return pins[7].level;
        if (pins[g].mode == PM_OUTPUT || pins[g].mode == PM_OPEN_DRAIN)
            return pins[g].level;
        return pins[g].mode == PM_PULLUP ? 1 : 0;
    }
    uint16_t adc(uint8_t g) const {
        return uint16_t(1650 + 1000 * std::sin(nowUs() / 1e6 * 3.14159 * (g + 1) * 0.5));
    }
    void send(uint8_t id, const uint8_t* p, size_t n) {
        if (own)
            own(id, p, n);
        else
            link.send(id, p, n);
    }
    void reply(uint8_t id, const Writer& w) {
        send(id, w.p, w.n);
    }
    void error(uint8_t msg, uint8_t code, uint8_t arg) {
        const uint8_t b[3] = {msg, code, arg};
        send(M_ERROR, b, 3);
    }
    bool okPin(uint8_t msg, uint8_t g, bool adcNeeded = false) {
        if (std::find(gpios.begin(), gpios.end(), g) == gpios.end() || (adcNeeded && !own && g > 3)) {
            error(msg, E_BAD_PIN, g);
            return false;
        }
        return true;
    }
    uint8_t spiByte(uint8_t tx) {
        if (spiCs != 6)
            return tx;
        if (spiFirst) {
            spiFirst = false;
            spiReg = tx;
            return 0x0F; // стан CC1101: IDLE
        }
        return spiReg == 0xF1 ? 0x14 : 0x00; // VERSION, решта — нулі
    }
    void write(uint8_t g, uint8_t v) {
        if (pins[g].mode != PM_OPEN_DRAIN)
            pins[g].mode = PM_OUTPUT;
        pins[g].level = v;
        pins[g].freq = 0;
    }

    void handle(uint8_t id, const uint8_t* body, size_t len) {
        dataSeen = true;
        Reader r(body, len);
        const bool hasAt = havePendingAt;
        const uint32_t at = pendingAt;
        havePendingAt = false;
        uint8_t out[MAX_MTU];
        Writer w(out, MAX_MTU - HDR - 2);
        switch (id) {
        case M_IDENTIFY: {
            const uint16_t off = r.u16();
            const size_t from = off < dict.size() ? off : dict.size();
            const size_t n = std::min<size_t>(dict.size() - from, 200);
            w.u16(off);
            w.u16(uint16_t(dict.size()));
            w.bytes(dict.data() + from, n);
            reply(M_IDENTIFY_R, w);
            break;
        }
        case M_CLOCK:
            w.u8(r.u8());
            w.u64(nowUs());
            reply(M_CLOCK_R, w);
            break;
        case M_AT:
            pendingAt = r.u32();
            havePendingAt = true;
            break;
        case M_SHUTDOWN:
            shutdown();
            break;
        case M_PIN_MODE: {
            const uint8_t g = r.u8(), m = r.u8(), v = r.u8();
            if (!okPin(id, g))
                break;
            pins[g].mode = m;
            pins[g].level = v;
            pins[g].freq = 0;
            break;
        }
        case M_PIN_WRITE: {
            const uint8_t g = r.u8(), v = r.u8();
            if (!okPin(id, g))
                break;
            if (hasAt && int32_t(at - clock32()) > 0)
                timed.push_back({at, id, g, v});
            else
                write(g, v);
            break;
        }
        case M_PIN_READ: {
            const uint8_t g = r.u8(), tag = r.u8();
            if (!okPin(id, g))
                break;
            w.u8(tag);
            w.u8(g);
            w.u8(read(g));
            reply(M_PIN_VALUE, w);
            break;
        }
        case M_PIN_WATCH: {
            const uint8_t g = r.u8(), deb = r.u8();
            if (!okPin(id, g))
                break;
            pins[g].watching = deb > 0;
            pins[g].stable = read(g);
            if (deb) {
                w.u8(g);
                w.u8(pins[g].stable);
                w.u32(clock32());
                reply(M_PIN_EVENT, w);
            }
            break;
        }
        case M_PWM: {
            const uint8_t g = r.u8();
            const uint32_t f = r.u32();
            const uint16_t d = r.u16();
            if (!okPin(id, g))
                break;
            pins[g].freq = f;
            pins[g].duty = d;
            break;
        }
        case M_ADC_READ: {
            const uint8_t g = r.u8(), tag = r.u8();
            if (!okPin(id, g, true))
                break;
            w.u8(tag);
            w.u8(g);
            w.u16(adc(g));
            reply(M_ADC_VALUE, w);
            break;
        }
        case M_ADC_STREAM: {
            const uint8_t g = r.u8();
            const uint16_t p = r.u16();
            if (!okPin(id, g, true))
                break;
            pins[g].adcPeriod = p;
            pins[g].adcNext = ms();
            break;
        }
        case M_I2C_SETUP: {
            const uint8_t bus = r.u8();
            r.u8();
            r.u8();
            const uint32_t f = r.u32();
            if (bus != 0) {
                error(id, E_BAD_ARG, bus);
                break;
            }
            i2cOn = f != 0;
            break;
        }
        case M_I2C_XFER: {
            const uint8_t bus = r.u8(), tag = r.u8(), addr = r.u8(), nread = r.u8();
            size_t wn = 0;
            const uint8_t* wd = r.rest(&wn);
            w.u8(tag);
            if (bus != 0 || !i2cOn) {
                w.u8(I2C_NOT_SETUP);
            } else if (addr != 0x76 && addr != 0x3C) {
                w.u8(I2C_NACK_ADDR);
            } else {
                w.u8(I2C_OK);
                uint8_t reg = wn ? wd[0] : 0;
                for (int i = 0; i < nread; i++, reg++)
                    w.u8(addr == 0x76 && reg == 0xD0 ? 0x60 : reg);
            }
            reply(M_I2C_RESULT, w);
            break;
        }
        case M_SPI_SETUP: {
            const uint8_t bus = r.u8();
            r.u8();
            r.u16();
            const uint32_t f = r.u32();
            if (bus != 0) {
                error(id, E_BAD_ARG, bus);
                break;
            }
            spiOn = f != 0;
            spiCs = -1;
            break;
        }
        case M_SPI_XFER: {
            const uint8_t bus = r.u8(), tag = r.u8();
            size_t n = 0, nread = 0;
            const uint8_t* ops = r.rest(&n);
            w.u8(tag);
            if (bus != 0 || !spiOn) {
                w.u8(SPI_NOT_SETUP);
            } else if (!spiValid(ops, n, &nread)) {
                w.u8(SPI_BAD_OPS);
            } else {
                w.u8(SPI_OK);
                Reader q(ops, n);
                SpiStep s;
                while (spiNext(q, s)) {
                    if (s.op == SO_SELECT) {
                        spiCs = s.pin;
                        spiFirst = true;
                    } else if (s.op == SO_DESELECT) {
                        spiCs = -1;
                    } else if (s.op == SO_PIN) {
                        write(s.pin, s.value);
                    }
                    for (int i = 0; i < s.n; i++) {
                        const uint8_t in = spiByte(s.data ? s.data[i] : 0);
                        if (s.op != SO_WRITE)
                            w.u8(in);
                    }
                }
            }
            reply(M_SPI_RESULT, w);
            break;
        }
        case M_PULSE_CAPTURE: {
            pulsePin = r.u8();
            pulseCap = true;
            pulseIn = false;
            pulseAt = ms() + 80; // вдавана затримка до сигналу
            break;
        }
        case M_PULSE_IN: {
            pulsePin = r.u8();
            pulseWant = r.u8();
            pulseCount = r.u16();
            r.u16();
            const uint8_t trig = r.u8();
            if (!r.ok || pulseCount == 0 || pulseCount > PULSE_IN_MAX || !okPin(id, pulsePin) || (trig != 0xFF && !okPin(id, trig)))
                break;
            pulseTrig = trig != 0xFF;
            pulseCap = pulseIn = true;
            pulseAt = ms() + 80;
            break;
        }
        case M_PULSE_LOAD: {
            const size_t off = r.u16();
            if (off + r.left() / 2 > PULSE_MAX_SEND) {
                error(id, E_BAD_ARG, 0);
                break;
            }
            pulseBuf.resize(off + r.left() / 2);
            for (size_t i = off; i < pulseBuf.size(); i++)
                pulseBuf[i] = r.u16();
            break;
        }
        case M_PULSE_SEND: {
            const uint8_t g = r.u8(), first = r.u8();
            const size_t n = r.u16();
            r.u16();
            r.u32();
            const uint32_t carrier = r.u32();
            if (!okPin(id, g))
                break;
            if (n == 0 || n > pulseBuf.size()) {
                error(id, E_BAD_ARG, g);
                break;
            }
            pulseSent.assign(pulseBuf.begin(), pulseBuf.begin() + std::ptrdiff_t(n));
            // ІЧ-приймач знімає несучу й перевертає рівень; OOK — як є
            pulseFirst = carrier ? !first : first;
            break;
        }
        case M_PULSE_STOP:
            pulseCap = false;
            break;
        case M_UART_SETUP: {
            const uint8_t u = r.u8(), rx = r.u8();
            r.u8();
            const uint32_t baud = r.u32();
            if (u > 1) {
                error(id, E_BAD_ARG, u);
                break;
            }
            uartOn[u] = baud != 0;
            gps[u] = uartOn[u] && rx == gpsPin;
            break;
        }
        case M_UART_WRITE: {
            const uint8_t u = r.u8();
            size_t n = 0;
            const uint8_t* d = r.rest(&n);
            if (u > 1 || !uartOn[u]) {
                error(id, E_NOT_SETUP, u);
                break;
            }
            for (size_t i = 0; i < n && !gps[u]; i++)
                uartOut[u] += char(toupper(d[i]));
            break;
        }
        default:
            error(id, E_UNSUPPORTED, 0);
        }
    }

    void shutdown() {
        for (auto& p : pins)
            p = P{};
        i2cOn = spiOn = false;
        spiCs = -1;
        pulseCap = false;
        uartOn[0] = uartOn[1] = gps[0] = gps[1] = false;
        timed.clear();
    }

    void onFrame(const uint8_t* f, size_t n) {
        const uint32_t now = ms();
        if (f[0] == K_HELLO && n >= 3) {
            if (!(session && sess == f[2] && dataSeen)) {
                shutdown();
                link.reset(f[2]);
                sess = f[2];
                session = true;
                dataSeen = false;
            }
            lastRx = now;
            const uint8_t wf[3] = {K_WELCOME, VERSION, f[2]};
            sendCb(nullptr, wf, 3);
        } else if (f[0] == K_DATA) {
            if (!session || link.receive(f, n, now) == Link::Rx::BadSession) {
                const uint8_t rf[1] = {K_RESET};
                sendCb(nullptr, rf, 1);
                return;
            }
            lastRx = now;
        } else if (f[0] == K_SEEK && n >= 34) {
            // відповідь на сполучення: [O][ver][host mac][pub 32][chip]
            uint8_t o[2 + 6 + 32 + 3] = {K_OFFER, VERSION};
            memcpy(o + 2, HOST_MAC, 6);
            for (int i = 0; i < 32; i++)
                o[8 + i] = uint8_t(0xA0 + i); // «ключ» модуля
            memcpy(o + 40, "sim", 3);
            sendCb(nullptr, o, sizeof o);
        }
    }

    // Надіслане перед цим (pulse_send) або вигадане: після trigger — відлуння 20 см, інакше сервосигнал 1,5 мс / 50 Гц
    void pulseInReport() {
        std::vector<uint32_t> all(pulseSent.begin(), pulseSent.end());
        uint8_t first = pulseFirst;
        if (all.empty()) {
            first = 1;
            if (pulseTrig)
                all = {1160};
            else
                for (int i = 0; i < 128; i++)
                    all.insert(all.end(), {1500, 18500});
        }
        pulseSent.clear();
        if (pulseWant < 2 && first != pulseWant && !all.empty()) {
            all.erase(all.begin());
            first = pulseWant;
        }
        const size_t total = std::min<size_t>(all.size(), pulseCount);
        size_t off = 0;
        do {
            uint8_t b[MAX_MTU];
            Writer w(b, MAX_MTU - HDR - 2);
            w.u8(pulsePin);
            w.u16(uint16_t(off));
            w.u16(uint16_t(total));
            w.u8(first);
            const size_t end = std::min(total, off + PULSE_IN_CHUNK);
            for (; off < end; off++)
                w.u32(all[off]);
            send(M_PULSE_IN_R, w.p, w.n);
        } while (off < total);
    }

    void poll() {
        const uint32_t now = ms();
        if (session && now - lastRx > 2000) {
            shutdown();
            session = false;
        }
        const uint32_t c = clock32();
        for (auto it = timed.begin(); it != timed.end();) {
            if (int32_t(it->at - c) <= 0) {
                write(it->pin, it->value);
                it = timed.erase(it);
            } else {
                ++it;
            }
        }
        for (uint8_t g : gpios) {
            P& p = pins[g];
            if (p.watching) {
                const uint8_t v = read(g);
                if (v != p.stable) {
                    p.stable = v;
                    uint8_t b[6];
                    Writer w(b, 6);
                    w.u8(g);
                    w.u8(v);
                    w.u32(c);
                    reply(M_PIN_EVENT, w);
                }
            }
            if (p.adcPeriod && int32_t(now - p.adcNext) >= 0) {
                p.adcNext = now + p.adcPeriod;
                uint8_t b[7];
                Writer w(b, 7);
                w.u8(g);
                w.u32(c);
                w.u16(adc(g));
                reply(M_ADC_REPORT, w);
            }
        }
        if (pulseCap && pulseIn && int32_t(now - pulseAt) >= 0) {
            pulseCap = false;
            pulseInReport();
        }
        if (pulseCap && !pulseIn && int32_t(now - pulseAt) >= 0) {
            pulseCap = false;
            // вигаданий OOK-кадр (first_level 1)
            static const uint16_t demo[] = {350, 350, 1050, 350, 350, 1050, 1050, 350,
                                            350, 1050, 350, 350, 1050, 350, 350, 1050};
            const bool own = !pulseSent.empty();
            const std::vector<uint16_t> all = own ? pulseSent : std::vector<uint16_t>(demo, demo + sizeof demo / sizeof demo[0]);
            pulseSent.clear();
            const size_t total = std::min<size_t>(all.size(), 384); // як S3
            for (size_t off = 0; off < total; off += PULSE_CHUNK) {
                uint8_t b[MAX_MTU];
                Writer w(b, MAX_MTU - HDR - 2);
                w.u8(pulsePin);
                w.u16(uint16_t(off));
                w.u16(uint16_t(total));
                w.u8(own ? pulseFirst : 1);
                for (size_t i = off; i < std::min(total, off + PULSE_CHUNK); i++)
                    w.u16(all[i]);
                send(M_PULSE_REPORT, w.p, w.n);
            }
        }
        if (int32_t(now - gpsNext) >= 0) {
            gpsNext = now + 1000;
            for (int u = 0; u < 2; u++)
                if (gps[u])
                    uartOut[u] += uart::gga(now);
        }
        for (int u = 0; u < 2; u++)
            if (!uartOut[u].empty()) {
                const size_t n = std::min<size_t>(uartOut[u].size(), 200);
                uint8_t b[201];
                b[0] = uint8_t(u);
                memcpy(b + 1, uartOut[u].data(), n);
                send(M_UART_DATA, b, n + 1);
                uartOut[u].erase(0, n);
            }
        if (session)
            link.poll(now);
    }
};

FakeModule* mod = nullptr;
} // namespace

uint64_t nowUs() {
    return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
}

bool radioStart(os::Signal* wake) {
    wakeSig = wake;
    if (!mod)
        mod = new FakeModule;
    up = true;
    os::log("[sim ext] radio on\n");
    return true;
}

void radioStop() {
    up = false;
    toHost.clear();
}

bool radioReceive(Rx& rx) {
    if (!up)
        return false;
    mod->poll();
    if (toHost.empty())
        return false;
    rx = toHost.front();
    toHost.pop_front();
    return true;
}

void radioSend(const uint8_t mac[6], const uint8_t* f, size_t n) {
    if (up && n && !memcmp(mac, MOD_MAC, 6))
        mod->onFrame(f, n);
}

void radioBroadcast(const uint8_t* f, size_t n) {
    if (up && n && f[0] == K_SEEK)
        mod->onFrame(f, n);
}

void radioSetPeer(const uint8_t*, const uint8_t*) {}
void radioRemovePeer(const uint8_t*) {}

int radioChannel() {
    return 1;
}

void radioPreferChannel(int) {}

void ownMac(uint8_t mac[6]) {
    memcpy(mac, HOST_MAC, 6);
}

bool genKey(KeyPair& k) {
    static std::mt19937 rng(std::random_device{}());
    for (int i = 0; i < 32; i++)
        k.priv[i] = k.pub[i] = uint8_t(rng());
    return true;
}

bool deriveLmk(const KeyPair& mine, const uint8_t peerPub[32], const uint8_t hostMac[6], const uint8_t modMac[6],
               uint8_t lmk[16]) {
    for (int i = 0; i < 16; i++)
        lmk[i] = uint8_t(mine.pub[i] ^ peerPub[i] ^ hostMac[i % 6] ^ modMac[i % 6]);
    return true;
}

// Власні піни: NILKA_EXT_PINS, вигаданий виконавець
#ifdef NILKA_EXT_PINS
namespace {
FakeModule* board = nullptr;
}
bool localSupported() {
    return true;
}
void localStart(ReplyFn reply) {
    static const extp::PinInfo PINS[] = NILKA_EXT_PINS;
    if (board)
        return;
    board = new FakeModule;
    board->own = reply;
    board->gpios.clear();
    board->gpsPin = NILKA_EXT_UART_RX;
    std::string pins = "pins=", names = "names=";
    for (const extp::PinInfo& p : PINS) {
        board->gpios.push_back(p.gpio);
        const std::string g = std::to_string(p.gpio);
        pins += g + (p.caps & CAP_ADC ? ":ioap " : p.caps & CAP_IN ? ":iop " : ":op ");
        names += g + ":" + p.name + " ";
    }
    board->dict = "nilka-ext 1\nfw=sim\nchip=" NILKA_BOARD_NAME "\nmac=-\ni2c=1\nspi=1\nuart=1\n" + pins + "\n" + names + "\n";
}
void localHandle(uint8_t id, const uint8_t* body, size_t len) {
    board->handle(id, body, len);
}
void localPoll() {
    if (board)
        board->poll();
}
bool localPulsing() {
    return board && board->pulseCap;
}
void localStop() {
    delete board;
    board = nullptr;
}
#else
bool localSupported() {
    return false;
}
void localStart(ReplyFn) {}
void localHandle(uint8_t, const uint8_t*, size_t) {}
void localPoll() {}
bool localPulsing() {
    return false;
}
void localStop() {}
#endif
int64_t localUntilTimerUs() {
    return -1;
}

} // namespace backend
} // namespace ext
} // namespace nilka
#endif
