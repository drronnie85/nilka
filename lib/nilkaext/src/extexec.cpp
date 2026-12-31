#include "extexec.h"

#if defined(ARDUINO)

#include <Arduino.h>
#include <HardwareSerial.h>
#include <SPI.h>
#include <esp32-hal-rmt.h>
#include <Wire.h>
#include <esp_timer.h>

namespace extp {

namespace {

constexpr int MAX_GPIO = 49;
constexpr size_t UART_CHUNK = 200;
// Прийняте по UART іде одним повідомленням, коли лінія замовкла на UART_GAP_MS або найстаршому байту UART_AGE_MS: на 9600
// бод шматки по 5 мс — це 5 байтів і ~100 радіокадрів на секунду
constexpr int32_t UART_GAP_MS = 5, UART_AGE_MS = 60;
constexpr int MAX_TIMED = 32;
constexpr int MAX_BUSES = 2;
constexpr int MAX_UARTS = 3;

// RX RMT без часткового прийому: кадр мусить влізти в пам'ять каналу (48 символів на блок; символ — 2 краї).
// RX-каналу можна віддати S3 — 4 блоки (усю RX-пам'ять), C3 — 2. Довше — хвіст кадру губиться.
#if defined(CONFIG_IDF_TARGET_ESP32S3)
constexpr size_t PULSE_RX_BLOCKS = 4;
#else
constexpr size_t PULSE_RX_BLOCKS = 2;
#endif
constexpr size_t PULSE_MAX_SYMBOLS = 48 * PULSE_RX_BLOCKS; // S3 — до 384 країв, C3 — 192
constexpr uint16_t PULSE_HW_FILTER_US = 3;     // апаратний фільтр RMT — до 255 тактів APB 80 МГц (~3.2 мкс); довші — програмно

constexpr size_t PULSE_SPLITS = 32; // запас половинок символів: тривалість, довша за PULSE_MAX_US, займає дві
constexpr size_t PULSE_BUF = PULSE_MAX_SEND + PULSE_SPLITS > PULSE_MAX_SYMBOLS * 2 ? PULSE_MAX_SEND + PULSE_SPLITS : PULSE_MAX_SYMBOLS * 2;

static_assert(PULSE_IN_MAX * 2 <= PULSE_BUF);

enum Use : uint8_t { U_NONE, U_GPIO, U_PWM, U_PULSE, U_I2C, U_UART, U_SPI };

inline bool onBus(uint8_t use) {
    return use >= U_I2C;
}

inline uint32_t clock32() {
    return uint32_t(esp_timer_get_time());
}

struct PinState {
    uint8_t use = U_NONE;
    uint8_t mode = PM_INPUT;
    uint8_t debounce = 0;
    bool watching = false;
    uint8_t stable = 0;
    uint32_t changeAt = 0; // мкс | 1; 0 — не змінюється
    uint32_t freq = 0;
    uint8_t res = 0;
    uint16_t adcPeriod = 0;
    uint32_t adcNext = 0;
};

struct Timed {
    bool used;
    uint32_t at;
    uint8_t msg, pin, value;
    uint32_t freq;
    uint16_t duty;
};

struct Bus {
    int sda = -1, scl = -1;
    bool on = false;
};

struct Spi {
    int sck = -1, miso = -1, mosi = -1;
    int cs = -1; // опущений зараз
    bool on = false;
    bool shared = false; // Config::shared
};

struct Pulse {
    int pin = -1;
    bool capturing = false, sending = false;
    uint32_t deadline = 0;    // millis: кінець захоплення
    uint32_t nextAt = 0;      // micros: коли повторити
    uint32_t gapUs = 0;
    uint16_t maxEdges = 0, repeatLeft = 0, minUs = 0;
    uint8_t firstLevel = 0;
    size_t sendSym = 0;       // символів у кадрі (для повтору)
    size_t symNum = 0;        // RMT RX: місткість -> кількість
    // M_PULSE_IN: пише edgeIsr, доки не full; режим піна (PinState) — той, що був
    bool edges = false;
    uint8_t want = 2, last = 0;
    uint16_t count = 0;
    uint32_t* durs = nullptr;
    uint32_t edgeAt = 0;
    volatile bool started = false, full = false;
    volatile uint16_t got = 0;
};

void edgeIsr(void* arg) {
    Pulse& p = *static_cast<Pulse*>(arg);
    const uint32_t now = clock32();
    if (!p.edges || p.full)
        return;
    const uint8_t v = uint8_t(gpio_get_level(gpio_num_t(p.pin)));
    if (!p.started) {
        if (p.want < 2 && v != p.want)
            return;
        p.firstLevel = v;
        p.started = true;
    } else {
        if (v == p.last)
            return; // пара країв, коротша за саме переривання: глітч — тривалість триває
        const uint16_t n = p.got;
        p.durs[n] = now - p.edgeAt;
        p.got = uint16_t(n + 1);
        p.full = n + 1 >= p.count;
    }
    p.last = v;
    p.edgeAt = now;
}

struct Port {
    int rx = -1, tx = -1;
    bool on = false;
    uint8_t buf[UART_CHUNK];
    size_t n = 0;
    uint32_t firstAt = 0, lastAt = 0;
};

} // namespace

struct Executor::State {
    PinState pins[MAX_GPIO];
    Timed timed[MAX_TIMED] = {};
    Bus buses[MAX_BUSES];
    Spi spis[MAX_BUSES];
    Pulse pulse;
    rmt_data_t* psym = nullptr; // PULSE_BUF половинок: символи RMT або (M_PULSE_LOAD) самі тривалості
    Port ports[MAX_UARTS];
    ~State() {
        free(psym);
    }
};

Executor::Executor(const Config& c, ReplyFn r, RoomFn rm, void* x)
    : s(new State), cfg(c), replyFn(r), roomFn(rm), ctx(x) {
    if (cfg.i2cBuses > MAX_BUSES)
        cfg.i2cBuses = MAX_BUSES;
    if (cfg.spiBuses > MAX_BUSES)
        cfg.spiBuses = MAX_BUSES;
    if (cfg.uartPorts > MAX_UARTS)
        cfg.uartPorts = MAX_UARTS;
    dict = "nilka-ext " + std::to_string(VERSION) + "\nfw=" + cfg.firmware + "\nchip=" + cfg.chip + "\nmac=" + cfg.mac +
           "\nclock=1000000\nmtu=" + std::to_string(MAX_MTU) + "\ni2c=" + std::to_string(cfg.i2cBuses) +
           "\nspi=" + std::to_string(cfg.spiBuses) + "\nuart=" + std::to_string(cfg.uartPorts) + "\npins=";
    std::string names;
    for (int i = 0; i < cfg.pinCount; i++) {
        const PinInfo& p = cfg.pins[i];
        if (i)
            dict += ' ';
        dict += std::to_string(p.gpio) + ':';
        if (p.caps & CAP_IN)
            dict += 'i';
        if (p.caps & CAP_OUT)
            dict += 'o';
        if (p.caps & CAP_ADC)
            dict += 'a';
        if (p.caps & CAP_PWM)
            dict += 'p';
        if (p.caps & CAP_STRAP)
            dict += '!';
        if (p.name) {
            names += names.empty() ? "" : " ";
            names += std::to_string(p.gpio) + ':' + p.name;
        }
    }
    dict += '\n';
    if (!names.empty())
        dict += "names=" + names + "\n";
}

Executor::~Executor() {
    delete s;
}

bool Executor::pulsing() const {
    return s->pulse.capturing || s->pulse.sending;
}

void Executor::begin() {
    for (int i = 0; i < cfg.pinCount; i++)
        idlePin(cfg.pins[i].gpio);
}

void Executor::idlePin(uint8_t gpio) {
    const PinInfo* pi = pinInfo(gpio);
    if (pi && (pi->caps & CAP_SHARED))
        return; // пін працює на екран
    pinMode(gpio, pi && (pi->caps & CAP_IDLE_UP) ? INPUT_PULLUP : INPUT);
}

const PinInfo* Executor::pinInfo(uint8_t gpio) const {
    for (int i = 0; i < cfg.pinCount; i++)
        if (cfg.pins[i].gpio == gpio)
            return &cfg.pins[i];
    return nullptr;
}

bool Executor::reply(uint8_t id, const uint8_t* b, size_t n) {
    return replyFn(ctx, id, b, n);
}

void Executor::error(uint8_t msg, uint8_t code, uint8_t arg) {
    const uint8_t b[3] = {msg, code, arg};
    reply(M_ERROR, b, 3);
}

int64_t Executor::untilTimerUs() const {
    int64_t best = -1;
    const uint32_t now = clock32();
    for (const auto& t : s->timed)
        if (t.used) {
            const int32_t d = int32_t(t.at - now);
            const int64_t v = d > 0 ? d : 0;
            if (best < 0 || v < best)
                best = v;
        }
    return best;
}

void Executor::applyWrite(uint8_t gpio, uint8_t v) {
    PinState& p = s->pins[gpio];
    if (p.use == U_PWM || s->pulse.pin == gpio)
        releasePin(gpio);
    p.use = U_GPIO;
    if (p.mode != PM_OUTPUT && p.mode != PM_OPEN_DRAIN) {
        p.mode = PM_OUTPUT;
        digitalWrite(gpio, v ? HIGH : LOW);
        pinMode(gpio, OUTPUT);
    }
    digitalWrite(gpio, v ? HIGH : LOW);
}

bool Executor::applyPwm(uint8_t gpio, uint32_t freq, uint16_t duty) {
    PinState& p = s->pins[gpio];
    if (freq == 0) {
        if (p.use == U_PWM)
            releasePin(gpio);
        return true;
    }
    if (p.use != U_PWM || p.freq != freq) {
        int res = 0;
        while (res < 14 && (40000000u >> (res + 1)) >= freq) // такт ledc в Arduino на S3 і C3 — кварц, 40 МГц
            res++;
        if (res < 1)
            return false;
        if (p.use == U_PWM)
            ledcDetach(gpio);
        p.watching = false;
        if (!ledcAttach(gpio, freq, uint8_t(res))) {
            p.use = U_NONE;
            return false;
        }
        p.use = U_PWM;
        p.freq = freq;
        p.res = uint8_t(res);
    }
    const uint32_t full = 1u << p.res;
    ledcWrite(gpio, duty == 65535 ? full : (uint32_t(duty) * full + 32768) >> 16);
    return true;
}

void Executor::runTimed() {
    const uint32_t now = clock32();
    for (;;) {
        Timed* next = nullptr;
        for (auto& t : s->timed)
            if (t.used && int32_t(t.at - now) <= 0 && (!next || int32_t(t.at - next->at) < 0))
                next = &t;
        if (!next)
            return;
        next->used = false;
        if (next->msg == M_PIN_WRITE)
            applyWrite(next->pin, next->value);
        else if (!applyPwm(next->pin, next->freq, next->duty))
            error(M_PWM, E_BAD_ARG, next->pin);
    }
}

bool Executor::schedule(bool has, uint32_t at, uint8_t msg, uint8_t pin, uint8_t value, uint32_t freq, uint16_t duty) {
    if (!has)
        return false;
    if (int32_t(at - clock32()) <= 0) {
        error(msg, E_LATE, pin);
        return false;
    }
    for (auto& t : s->timed)
        if (!t.used) {
            t = {true, at, msg, pin, value, freq, duty};
            return true;
        }
    error(msg, E_OVERFLOW, pin);
    return false;
}

void Executor::releasePin(uint8_t gpio) {
    PinState& p = s->pins[gpio];
    if (p.use == U_PWM)
        ledcDetach(gpio);
    if (s->pulse.pin == gpio)
        closePulse(); // інакше RMT лишився б на піні, а closePulse згодом скинув би чужий режим
    p = PinState{};
    idlePin(gpio);
    for (auto& t : s->timed)
        if (t.used && t.pin == gpio)
            t.used = false;
}

void Executor::closeI2c(int b) {
    Bus& bus = s->buses[b];
    if (!bus.on)
        return;
    cfg.wires[b]->end();
    for (int g : {bus.sda, bus.scl})
        if (g >= 0) {
            s->pins[g] = PinState{};
            pinMode(g, INPUT);
        }
    bus = Bus{};
}

void Executor::closeSpi(int b) {
    Spi& spi = s->spis[b];
    if (!spi.on)
        return;
    spiDeselect(b);
    if (spi.shared) {
        cfg.shared->end();
        spi = Spi{};
        return;
    }
    cfg.spis[b]->end();
    for (int g : {spi.sck, spi.miso, spi.mosi})
        if (g >= 0) {
            s->pins[g] = PinState{};
            pinMode(g, INPUT);
        }
    spi = Spi{};
}

void Executor::spiDeselect(int b) {
    Spi& spi = s->spis[b];
    if (spi.cs < 0)
        return;
    digitalWrite(uint8_t(spi.cs), HIGH);
    spi.cs = -1;
    if (spi.shared)
        cfg.shared->release();
}

// Кроки вже перевірені (spiValid); прийняте — в out
uint8_t Executor::runSpi(int b, const uint8_t* ops, size_t n, Writer& out) {
    Spi& spi = s->spis[b];
    SPIClass* const hw = spi.shared ? nullptr : cfg.spis[b];
    uint8_t buf[MAX_MTU];
    Reader r(ops, n);
    SpiStep st;
    uint8_t res = SPI_OK;
    auto output = [&](uint8_t g) {
        const PinInfo* pi = g < MAX_GPIO ? pinInfo(g) : nullptr;
        return pi && (pi->caps & CAP_OUT) && !onBus(s->pins[g].use);
    };
    while (res == SPI_OK && spiNext(r, st)) {
        switch (st.op) {
        case SO_SELECT:
            if (!output(st.pin)) {
                res = SPI_BAD_PIN;
                break;
            }
            if (spi.cs != st.pin)
                spiDeselect(b);
            if (spi.shared && spi.cs < 0)
                cfg.shared->acquire();
            applyWrite(st.pin, 0);
            spi.cs = st.pin;
            break;
        case SO_DESELECT:
            spiDeselect(b);
            break;
        case SO_XFER:
        case SO_WRITE:
        case SO_READ:
            if (!hw) {
                if (spi.cs < 0 || !cfg.shared->transfer(st.data, st.op == SO_WRITE ? nullptr : buf, st.n))
                    res = SPI_BAD_OPS; // без CS шину не зайнято
            } else if (st.op == SO_XFER) {
                hw->transferBytes(st.data, buf, st.n);
            } else if (st.op == SO_WRITE) {
                hw->writeBytes(st.data, st.n);
            } else {
                memset(buf, 0, st.n);
                hw->transfer(buf, st.n);
            }
            if (st.op != SO_WRITE)
                out.bytes(buf, st.n);
            break;
        case SO_DELAY:
            delayMicroseconds(st.us);
            break;
        case SO_PIN:
            if (output(st.pin))
                applyWrite(st.pin, st.value);
            else
                res = SPI_BAD_PIN;
            break;
        case SO_WAIT: {
            const PinInfo* pi = st.pin < MAX_GPIO ? pinInfo(st.pin) : nullptr;
            if (!pi || !(pi->caps & CAP_IN) || (onBus(s->pins[st.pin].use) && st.pin != spi.miso)) {
                res = SPI_BAD_PIN;
                break;
            }
            const uint32_t t0 = clock32();
            while (gpio_get_level(gpio_num_t(st.pin)) != (st.value ? 1 : 0))
                if (clock32() - t0 >= st.us) {
                    res = SPI_TIMEOUT;
                    break;
                }
            break;
        }
        }
    }
    if (res == SPI_OK && spi.shared && spi.cs >= 0)
        res = SPI_BAD_OPS;
    if (res != SPI_OK)
        spiDeselect(b);
    return res;
}

void Executor::closeUart(int u) {
    Port& p = s->ports[u];
    if (!p.on)
        return;
    cfg.uarts[u]->end();
    for (int g : {p.rx, p.tx})
        if (g >= 0) {
            s->pins[g] = PinState{};
            pinMode(g, INPUT);
        }
    p.on = false;
    p.rx = p.tx = -1;
    p.n = 0;
}

void Executor::shutdown() {
    for (auto& t : s->timed)
        t.used = false;
    havePendingAt = false;
    if (s->pulse.pin >= 0)
        closePulse();
    for (int b = 0; b < cfg.i2cBuses; b++)
        closeI2c(b);
    for (int b = 0; b < cfg.spiBuses; b++)
        closeSpi(b);
    for (int u = 0; u < cfg.uartPorts; u++)
        closeUart(u);
    for (int i = 0; i < cfg.pinCount; i++) {
        const uint8_t g = cfg.pins[i].gpio;
        if (s->pins[g].use != U_NONE || s->pins[g].mode != PM_INPUT)
            releasePin(g);
    }
}

bool Executor::claimable(uint8_t msg, uint8_t gpio, uint8_t need) {
    const PinInfo* pi = gpio < MAX_GPIO ? pinInfo(gpio) : nullptr;
    if (!pi || (pi->caps & need) != need) {
        error(msg, E_BAD_PIN, gpio);
        return false;
    }
    if (onBus(s->pins[gpio].use)) {
        error(msg, E_BUSY, gpio);
        return false;
    }
    return true;
}

bool Executor::claimBus(uint8_t msg, int gpio, uint8_t use) {
    if (gpio < 0)
        return true;
    const PinInfo* pi = gpio < MAX_GPIO ? pinInfo(uint8_t(gpio)) : nullptr;
    if (!pi || (pi->caps & (CAP_IN | CAP_OUT)) != (CAP_IN | CAP_OUT)) {
        error(msg, E_BAD_PIN, uint8_t(gpio));
        return false;
    }
    if (onBus(s->pins[gpio].use)) {
        error(msg, E_BUSY, uint8_t(gpio));
        return false;
    }
    releasePin(uint8_t(gpio));
    s->pins[gpio].use = use;
    return true;
}

bool Executor::ensurePulseBuf() {
    if (!s->psym)
        s->psym = static_cast<rmt_data_t*>(malloc(PULSE_BUF * sizeof(uint16_t)));
    return s->psym != nullptr;
}

void Executor::closePulse() {
    Pulse& p = s->pulse;
    if (p.edges) {
        detachInterrupt(uint8_t(p.pin));
    } else if (p.pin >= 0) {
        rmtDeinit(p.pin);
        pinMode(p.pin, INPUT);
        if (p.pin < MAX_GPIO)
            s->pins[p.pin] = PinState{};
    }
    p = Pulse{};
}

void Executor::pollPulse() {
    Pulse& p = s->pulse;
    if (p.edges) {
        if (!p.full && int32_t(millis() - p.deadline) < 0)
            return;
        detachInterrupt(uint8_t(p.pin)); // далі буфер не змінюється
        const size_t total = p.got;
        size_t off = 0;
        do {
            const size_t cnt = total - off < PULSE_IN_CHUNK ? total - off : PULSE_IN_CHUNK;
            uint8_t b[MAX_MTU];
            Writer w(b, sizeof b);
            w.u8(uint8_t(p.pin));
            w.u16(uint16_t(off));
            w.u16(uint16_t(total));
            w.u8(p.firstLevel);
            for (size_t j = 0; j < cnt; j++)
                w.u32(p.durs[off + j]);
            reply(M_PULSE_IN_R, b, w.n);
            off += cnt;
        } while (off < total);
        closePulse();
    } else if (p.capturing) {
        if (rmtReceiveCompleted(p.pin)) {
            // Тривалості підряд (на місці: символ — 4 байти, дві тривалості u16 — теж 4)
            uint16_t* d = reinterpret_cast<uint16_t*>(s->psym);
            size_t total = 0;
            const uint8_t first = p.symNum ? uint8_t(s->psym[0].level0) : 0;
            for (size_t i = 0; i < p.symNum; i++) {
                const rmt_data_t sym = s->psym[i];
                if (sym.duration0 == 0)
                    break;
                d[total++] = uint16_t(sym.duration0);
                if (sym.duration1 == 0)
                    break;
                d[total++] = uint16_t(sym.duration1);
            }
            // Глітч коротший за min (апаратний фільтр — лише ~3 мкс): зливаємо його й наступний з попереднім —
            // чергування рівнів зберігається
            if (p.minUs > PULSE_HW_FILTER_US) {
                size_t o = 0;
                for (size_t i = 0; i < total; i++) {
                    if (d[i] < p.minUs && o > 0) {
                        uint32_t v = uint32_t(d[o - 1]) + d[i] + (i + 1 < total ? d[i + 1] : 0);
                        d[o - 1] = uint16_t(v > 65535 ? 65535 : v);
                        i++;
                        continue;
                    }
                    d[o++] = d[i];
                }
                total = o;
            }
            if (total > p.maxEdges)
                total = p.maxEdges;
            const uint8_t pin = uint8_t(p.pin);
            size_t off = 0;
            do {
                const size_t cnt = total - off < PULSE_CHUNK ? total - off : PULSE_CHUNK;
                uint8_t b[MAX_MTU];
                Writer w(b, sizeof b);
                w.u8(pin);
                w.u16(uint16_t(off));
                w.u16(uint16_t(total));
                w.u8(off == 0 ? first : 0);
                for (size_t j = 0; j < cnt; j++)
                    w.u16(d[off + j]);
                reply(M_PULSE_REPORT, b, w.n);
                off += cnt;
            } while (off < total);
            closePulse();
        } else if (int32_t(millis() - p.deadline) >= 0) {
            uint8_t b[6];
            Writer w(b, sizeof b);
            w.u8(uint8_t(p.pin));
            w.u16(0);
            w.u16(0);
            w.u8(0);
            reply(M_PULSE_REPORT, b, w.n);
            closePulse();
        }
    } else if (p.sending) {
        if (!rmtTransmitCompleted(p.pin))
            return;
        if (p.repeatLeft == 0) {
            closePulse();
            return;
        }
        if (p.gapUs) {
            if (p.nextAt == 0) {
                p.nextAt = clock32() + p.gapUs;
                return;
            }
            if (int32_t(clock32() - p.nextAt) < 0)
                return;
            p.nextAt = 0;
        }
        if (rmtWriteAsync(p.pin, s->psym, p.sendSym))
            p.repeatLeft--;
        else
            closePulse();
    }
}

void Executor::handle(uint8_t id, const uint8_t* body, size_t len) {
    Reader r(body, len);
    const bool hasAt = havePendingAt;
    const uint32_t at = pendingAt;
    havePendingAt = false;
    uint8_t out[MAX_MTU];
    Writer w(out, MAX_MTU - HDR - 2);

    switch (id) {
    case M_IDENTIFY: {
        const uint16_t off = r.u16();
        const size_t total = dict.size();
        const size_t from = off < total ? off : total;
        const size_t n = total - from < 200 ? total - from : 200;
        w.u16(off);
        w.u16(uint16_t(total));
        w.bytes(dict.data() + from, n);
        reply(M_IDENTIFY_R, out, w.n);
        break;
    }
    case M_CLOCK:
        w.u8(r.u8());
        w.u64(uint64_t(esp_timer_get_time()));
        reply(M_CLOCK_R, out, w.n);
        break;
    case M_AT:
        pendingAt = r.u32();
        havePendingAt = r.ok;
        break;
    case M_SHUTDOWN:
        shutdown();
        break;
    case M_PIN_MODE: {
        const uint8_t g = r.u8(), mode = r.u8(), v = r.u8();
        if (!r.ok || mode > PM_OPEN_DRAIN) {
            error(id, E_BAD_ARG, g);
            break;
        }
        const bool out_ = mode == PM_OUTPUT || mode == PM_OPEN_DRAIN;
        if (!claimable(id, g, out_ ? CAP_OUT : CAP_IN))
            break;
        PinState& p = s->pins[g];
        if (p.use == U_PWM || s->pulse.pin == g)
            releasePin(g);
        p.use = U_GPIO;
        p.mode = mode;
        static const uint8_t modes[] = {INPUT, OUTPUT, INPUT_PULLUP, INPUT_PULLDOWN, OUTPUT_OPEN_DRAIN};
        if (out_)
            digitalWrite(g, v ? HIGH : LOW); // рівень до перемикання на вихід — без сплеску
        pinMode(g, modes[mode]);
        if (out_)
            digitalWrite(g, v ? HIGH : LOW);
        break;
    }
    case M_PIN_WRITE: {
        const uint8_t g = r.u8(), v = r.u8();
        if (!r.ok || !claimable(id, g, CAP_OUT))
            break;
        if (!schedule(hasAt, at, id, g, v, 0, 0))
            applyWrite(g, v);
        break;
    }
    case M_PIN_READ: {
        const uint8_t g = r.u8(), tag = r.u8();
        if (!r.ok || !claimable(id, g, CAP_IN))
            break;
        w.u8(tag);
        w.u8(g);
        w.u8(uint8_t(digitalRead(g)));
        reply(M_PIN_VALUE, out, w.n);
        break;
    }
    case M_PIN_WATCH: {
        const uint8_t g = r.u8(), deb = r.u8();
        if (!r.ok || !claimable(id, g, CAP_IN))
            break;
        PinState& p = s->pins[g];
        if (p.use == U_PWM)
            releasePin(g);
        if (p.use == U_NONE) {
            p.use = U_GPIO;
            pinMode(g, INPUT);
        }
        p.watching = deb > 0;
        p.debounce = deb;
        p.stable = uint8_t(digitalRead(g));
        p.changeAt = 0;
        if (p.watching) { // поточний стан — одразу
            w.u8(g);
            w.u8(p.stable);
            w.u32(clock32());
            reply(M_PIN_EVENT, out, w.n);
        }
        break;
    }
    case M_PWM: {
        const uint8_t g = r.u8();
        const uint32_t freq = r.u32();
        const uint16_t duty = r.u16();
        if (!r.ok || !claimable(id, g, freq ? CAP_PWM : 0))
            break;
        if (!schedule(hasAt, at, id, g, 0, freq, duty) && !applyPwm(g, freq, duty))
            error(id, E_BAD_ARG, g);
        break;
    }
    case M_ADC_READ: {
        const uint8_t g = r.u8(), tag = r.u8();
        if (!r.ok || !claimable(id, g, CAP_ADC))
            break;
        if (s->pins[g].use == U_PWM)
            releasePin(g);
        w.u8(tag);
        w.u8(g);
        w.u16(uint16_t(analogReadMilliVolts(g)));
        reply(M_ADC_VALUE, out, w.n);
        break;
    }
    case M_ADC_STREAM: {
        const uint8_t g = r.u8();
        const uint16_t period = r.u16();
        if (!r.ok || !claimable(id, g, CAP_ADC))
            break;
        if (s->pins[g].use == U_PWM)
            releasePin(g);
        s->pins[g].adcPeriod = period;
        s->pins[g].adcNext = millis();
        break;
    }
    case M_I2C_SETUP: {
        const uint8_t b = r.u8(), sda = r.u8(), scl = r.u8();
        const uint32_t freq = r.u32();
        if (!r.ok || b >= cfg.i2cBuses) {
            error(id, E_BAD_ARG, b);
            break;
        }
        closeI2c(b);
        if (freq == 0)
            break;
        if (sda == scl) {
            error(id, E_BAD_ARG, b);
            break;
        }
        if (!claimBus(id, sda, U_I2C) || !claimBus(id, scl, U_I2C)) {
            if (sda < MAX_GPIO && s->pins[sda].use == U_I2C)
                s->pins[sda].use = U_NONE;
            break;
        }
        Bus& bus = s->buses[b];
        bus.sda = sda;
        bus.scl = scl;
        bus.on = cfg.wires[b]->begin(sda, scl, freq);
        if (!bus.on) {
            bus.on = true;
            closeI2c(b);
            error(id, E_BAD_ARG, b);
        }
        break;
    }
    case M_I2C_XFER: {
        const uint8_t b = r.u8(), tag = r.u8(), addr = r.u8(), nread = r.u8();
        size_t wn = 0;
        const uint8_t* wd = r.rest(&wn);
        w.u8(tag);
        if (!r.ok || b >= cfg.i2cBuses || !s->buses[b].on) {
            w.u8(I2C_NOT_SETUP);
            reply(M_I2C_RESULT, out, w.n);
            break;
        }
        if (nread > MAX_MTU - HDR - 2 - 2) {
            w.u8(I2C_TOO_LONG);
            reply(M_I2C_RESULT, out, w.n);
            break;
        }
        TwoWire& wire = *cfg.wires[b];
        uint8_t st = I2C_OK;
        if (wn > 0 || nread == 0) { // без запису і nread == 0 — перевірка адреси (scan)
            wire.beginTransmission(addr);
            wire.write(wd, wn);
            st = wire.endTransmission(nread == 0);
            if (st > I2C_TIMEOUT)
                st = I2C_ERROR;
        }
        w.u8(st);
        if (st == I2C_OK && nread > 0) {
            const size_t got = wire.requestFrom(addr, nread);
            for (size_t i = 0; i < got; i++)
                w.u8(uint8_t(wire.read()));
            if (got < nread)
                out[1] = I2C_NACK_ADDR;
        }
        reply(M_I2C_RESULT, out, w.n);
        break;
    }
    case M_SPI_SETUP: {
        const uint8_t b = r.u8(), sck = r.u8(), miso = r.u8(), mosi = r.u8();
        const uint32_t freq = r.u32();
        const uint8_t mode = r.u8();
        if (!r.ok || b >= cfg.spiBuses || mode > 3 || (freq && freq < SPI_MIN_HZ)) {
            error(id, E_BAD_ARG, b);
            break;
        }
        closeSpi(b);
        if (freq == 0)
            break;
        const int pins[3] = {sck, miso == 0xFF ? -1 : miso, mosi == 0xFF ? -1 : mosi};
        if (sck == 0xFF || (pins[1] < 0 && pins[2] < 0) || pins[0] == pins[1] || pins[0] == pins[2] || pins[1] == pins[2]) {
            error(id, E_BAD_ARG, b);
            break;
        }
        if (cfg.shared && pins[0] == cfg.shared->sck) {
            Spi& spi = s->spis[b];
            bool taken = pins[1] != cfg.shared->miso || pins[2] != cfg.shared->mosi;
            for (int i = 0; i < cfg.spiBuses; i++)
                taken = taken || (s->spis[i].on && s->spis[i].shared);
            if (taken || !cfg.shared->begin(freq, mode)) {
                error(id, E_BAD_ARG, b);
                break;
            }
            spi.on = spi.shared = true;
            break;
        }
        int got = 0;
        while (got < 3 && claimBus(id, pins[got], U_SPI))
            got++;
        if (got < 3) {
            while (got-- > 0)
                if (pins[got] >= 0)
                    s->pins[pins[got]].use = U_NONE;
            break;
        }
        Spi& spi = s->spis[b];
        spi.sck = pins[0];
        spi.miso = pins[1];
        spi.mosi = pins[2];
        spi.on = true;
        if (!cfg.spis[b]->begin(int8_t(pins[0]), int8_t(pins[1]), int8_t(pins[2]))) {
            closeSpi(b);
            error(id, E_BAD_ARG, b);
            break;
        }
        static const uint8_t modes[] = {SPI_MODE0, SPI_MODE1, SPI_MODE2, SPI_MODE3};
        cfg.spis[b]->setFrequency(freq);
        cfg.spis[b]->setDataMode(modes[mode]);
        break;
    }
    case M_SPI_XFER: {
        const uint8_t b = r.u8(), tag = r.u8();
        size_t n = 0, nread = 0;
        const uint8_t* ops = r.rest(&n);
        w.u8(tag);
        w.u8(SPI_NOT_SETUP);
        if (r.ok && b < cfg.spiBuses && s->spis[b].on)
            out[1] = spiValid(ops, n, &nread) ? runSpi(b, ops, n, w) : uint8_t(SPI_BAD_OPS);
        reply(M_SPI_RESULT, out, w.n);
        break;
    }
    case M_UART_SETUP: {
        const uint8_t u = r.u8(), rx = r.u8(), tx = r.u8();
        const uint32_t baud = r.u32();
        const uint8_t c = r.u8();
        if (!r.ok || u >= cfg.uartPorts) {
            error(id, E_BAD_ARG, u);
            break;
        }
        closeUart(u);
        if (baud == 0)
            break;
        const int rxp = rx == 0xFF ? -1 : rx, txp = tx == 0xFF ? -1 : tx;
        if ((rxp < 0 && txp < 0) || rxp == txp) {
            error(id, E_BAD_ARG, u);
            break;
        }
        if (!claimBus(id, rxp, U_UART) || !claimBus(id, txp, U_UART)) {
            if (rxp >= 0 && s->pins[rxp].use == U_UART)
                s->pins[rxp].use = U_NONE;
            break;
        }
        // SERIAL_xyz ядра: 0x8000000 | (біти даних - 5) << 2 | стоп (0x10 — 1, 0x30 — 2) | парність (2 even, 3 odd)
        const uint8_t par = (c >> 2) & 3;
        const uint32_t conf =
            0x8000000u | uint32_t(c & 3) << 2 | ((c & 16) ? 0x30u : 0x10u) | (par == 1 ? 2u : par == 2 ? 3u : 0u);
        HardwareSerial& ser = *cfg.uarts[u];
        ser.setRxBufferSize(2048);
        ser.setTxBufferSize(2048);
        ser.begin(baud, conf, rxp, txp);
        Port& p = s->ports[u];
        p.rx = rxp;
        p.tx = txp;
        p.on = true;
        p.n = 0;
        break;
    }
    case M_UART_WRITE: {
        const uint8_t u = r.u8();
        size_t n = 0;
        const uint8_t* d = r.rest(&n);
        if (!r.ok || u >= cfg.uartPorts || !s->ports[u].on || s->ports[u].tx < 0) {
            error(id, E_NOT_SETUP, u);
            break;
        }
        const size_t room = size_t(cfg.uarts[u]->availableForWrite());
        cfg.uarts[u]->write(d, n < room ? n : room);
        if (n > room)
            error(id, E_OVERFLOW, u);
        break;
    }
    case M_PULSE_CAPTURE: {
        const uint8_t g = r.u8();
        const uint16_t gap = r.u16(), minv = r.u16(), tmo = r.u16(), maxe = r.u16();
        if (!r.ok) {
            error(id, E_BAD_ARG, g);
            break;
        }
        if (!claimable(id, g, CAP_IN))
            break;
        if (pulsing()) {
            error(id, E_BUSY, g);
            break;
        }
        if (!ensurePulseBuf()) {
            error(id, E_UNSUPPORTED, g);
            break;
        }
        releasePin(g);
        if (!rmtInit(g, RMT_RX_MODE, rmt_reserve_memsize_t(PULSE_RX_BLOCKS), 1000000)) {
            error(id, E_BAD_ARG, g);
            break;
        }
        rmtSetRxMaxThreshold(g, gap ? (gap > PULSE_MAX_US ? PULSE_MAX_US : gap) : 5000);
        // Апаратний фільтр — до ~3 мкс (більше rmt_receive відкидає); решта — програмно у pollPulse
        rmtSetRxMinThreshold(g, uint8_t(minv < PULSE_HW_FILTER_US ? minv : PULSE_HW_FILTER_US));
        s->pins[g].use = U_PULSE;
        Pulse& p = s->pulse;
        p.pin = g;
        p.capturing = true;
        p.minUs = minv;
        p.maxEdges = maxe ? (maxe > PULSE_MAX_SYMBOLS * 2 ? uint16_t(PULSE_MAX_SYMBOLS * 2) : maxe)
                          : uint16_t(PULSE_MAX_SYMBOLS * 2);
        p.symNum = PULSE_MAX_SYMBOLS;
        p.deadline = millis() + (tmo ? tmo : 5000);
        if (!rmtReadAsync(g, s->psym, &p.symNum)) {
            closePulse();
            error(id, E_BAD_ARG, g);
        }
        break;
    }
    case M_PULSE_IN: {
        const uint8_t g = r.u8(), level = r.u8();
        const uint16_t count = r.u16(), tmo = r.u16();
        const uint8_t trig = r.u8();
        if (!r.ok || level > 2 || count == 0 || count > PULSE_IN_MAX || trig == g) {
            error(id, E_BAD_ARG, g);
            break;
        }
        if (!claimable(id, g, CAP_IN))
            break;
        const PinInfo* ti = trig < MAX_GPIO ? pinInfo(trig) : nullptr;
        if (trig != 0xFF && (!ti || !(ti->caps & CAP_OUT) || onBus(s->pins[trig].use))) {
            error(id, E_BAD_PIN, g); // arg — пін виміру: за ним хост упізнає відмову
            break;
        }
        if (pulsing()) {
            error(id, E_BUSY, g);
            break;
        }
        if (!ensurePulseBuf()) {
            error(id, E_UNSUPPORTED, g);
            break;
        }
        PinState& ps = s->pins[g];
        if (ps.use == U_PWM || ps.mode == PM_OUTPUT || ps.mode == PM_OPEN_DRAIN)
            releasePin(g);
        if (ps.use == U_NONE) {
            ps.use = U_GPIO;
            pinMode(g, INPUT);
        }
        if (trig != 0xFF)
            applyWrite(trig, 0);
        Pulse& p = s->pulse;
        p.pin = g;
        p.capturing = true;
        p.want = level;
        p.count = count;
        p.durs = reinterpret_cast<uint32_t*>(s->psym);
        p.deadline = millis() + (tmo ? tmo : 1000);
        p.edges = true;
        attachInterruptArg(g, edgeIsr, &p, CHANGE);
        if (trig != 0xFF) {
            delayMicroseconds(4); // чистий нуль перед запуском
            digitalWrite(trig, HIGH);
            delayMicroseconds(PULSE_TRIGGER_US);
            digitalWrite(trig, LOW);
        }
        break;
    }
    case M_PULSE_LOAD: {
        const size_t off = r.u16();
        if (!r.ok || off + r.left() / 2 > PULSE_MAX_SEND) {
            error(id, E_BAD_ARG, 0);
            break;
        }
        if (pulsing()) {
            error(id, E_BUSY, uint8_t(s->pulse.pin));
            break;
        }
        if (!ensurePulseBuf()) {
            error(id, E_UNSUPPORTED, 0);
            break;
        }
        uint16_t* d = reinterpret_cast<uint16_t*>(s->psym) + off;
        while (r.left() >= 2)
            *d++ = r.u16();
        break;
    }
    case M_PULSE_SEND: {
        const uint8_t g = r.u8(), first = r.u8();
        const size_t count = r.u16();
        const uint16_t rep = r.u16();
        const uint32_t gap = r.u32(), carrier = r.u32();
        const uint8_t duty = r.u8();
        if (!r.ok || count == 0 || count > PULSE_MAX_SEND || !s->psym) {
            error(id, E_BAD_ARG, g);
            break;
        }
        if (!claimable(id, g, CAP_OUT))
            break;
        if (pulsing()) {
            error(id, E_BUSY, g);
            break;
        }
        // Тривалості -> половинки символів RMT (15 біт часу + рівень) на місці, з кінця: довга ділиться надвоє й зсуває хвіст
        uint16_t* d = reinterpret_cast<uint16_t*>(s->psym);
        size_t halves = count;
        bool zero = false;
        for (size_t i = 0; i < count; i++) {
            halves += d[i] > PULSE_MAX_US ? (d[i] > 2 * PULSE_MAX_US ? 2 : 1) : 0;
            zero = zero || d[i] == 0; // для RMT 0 — кінець
        }
        if (zero || halves + 1 > PULSE_MAX_SEND + PULSE_SPLITS) {
            error(id, E_BAD_ARG, g);
            break;
        }
        if (halves & 1)
            d[halves] = 0;
        size_t o = halves;
        for (size_t i = count; i-- > 0;) {
            uint32_t us = d[i];
            const uint16_t level = (first ^ (i & 1)) & 1 ? 0x8000 : 0;
            while (us > PULSE_MAX_US) {
                d[--o] = uint16_t(PULSE_MAX_US | level);
                us -= PULSE_MAX_US;
            }
            d[--o] = uint16_t(us | level);
        }
        const size_t ns = (halves + 1) / 2;
        releasePin(g);
        if (!rmtInit(g, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_2, 1000000)) {
            error(id, E_BAD_ARG, g);
            break;
        }
        rmtSetEOT(g, 0);
        s->pins[g].use = U_PULSE;
        Pulse& p = s->pulse;
        p.pin = g;
        p.sending = true;
        p.sendSym = ns;
        p.repeatLeft = rep ? rep : 1;
        p.gapUs = gap;
        p.nextAt = 0;
        // Третій аргумент — polarity_active_low, хоч опис у ядрі каже навпаки: false — несуча на рівні 1
        if ((carrier && !rmtSetCarrier(g, true, false, carrier, float(duty ? duty : 33) / 100)) || !rmtWriteAsync(g, s->psym, ns)) {
            closePulse();
            error(id, E_BAD_ARG, g);
            break;
        }
        p.repeatLeft--;
        break;
    }
    case M_PULSE_STOP: {
        const uint8_t g = r.u8();
        if (s->pulse.pin == g)
            closePulse();
        break;
    }
    default:
        error(id, E_UNSUPPORTED, 0);
    }
}

void Executor::poll() {
    runTimed();
    pollPulse();
    const uint32_t ms = millis();
    const uint32_t us = clock32();
    for (int i = 0; i < cfg.pinCount; i++) {
        const uint8_t g = cfg.pins[i].gpio;
        PinState& p = s->pins[g];
        if (p.watching) {
            const uint8_t v = uint8_t(digitalRead(g));
            if (v == p.stable)
                p.changeAt = 0;
            else if (!p.changeAt)
                p.changeAt = us | 1;
            else if (us - p.changeAt >= uint32_t(p.debounce) * 1000 && roomFn(ctx) >= 6) {
                p.stable = v;
                uint8_t b[6];
                Writer w(b, 6);
                w.u8(g);
                w.u8(v);
                w.u32(p.changeAt);
                p.changeAt = 0;
                reply(M_PIN_EVENT, b, w.n);
            }
        }
        if (p.adcPeriod && int32_t(ms - p.adcNext) >= 0 && roomFn(ctx) >= 7) {
            p.adcNext = ms + p.adcPeriod;
            uint8_t b[7];
            Writer w(b, 7);
            w.u8(g);
            w.u32(us);
            w.u16(uint16_t(analogReadMilliVolts(g)));
            reply(M_ADC_REPORT, b, w.n);
        }
    }
    for (int u = 0; u < cfg.uartPorts; u++) {
        Port& p = s->ports[u];
        if (!p.on || p.rx < 0)
            continue;
        HardwareSerial& ser = *cfg.uarts[u];
        while (p.n < UART_CHUNK && ser.available() > 0) {
            if (p.n == 0)
                p.firstAt = ms;
            p.lastAt = ms;
            p.buf[p.n++] = uint8_t(ser.read());
        }
        if (p.n && (p.n >= UART_CHUNK - 40 || int32_t(ms - p.lastAt) >= UART_GAP_MS || int32_t(ms - p.firstAt) >= UART_AGE_MS) && roomFn(ctx) >= p.n + 1) {
            uint8_t b[UART_CHUNK + 1];
            b[0] = uint8_t(u);
            memcpy(b + 1, p.buf, p.n);
            reply(M_UART_DATA, b, p.n + 1);
            p.n = 0;
        }
    }
}

} // namespace extp

#endif
