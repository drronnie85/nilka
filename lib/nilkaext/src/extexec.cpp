#include "extexec.h"

#if defined(ARDUINO)

#include <Arduino.h>
#include <HardwareSerial.h>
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

enum Use : uint8_t { U_NONE, U_GPIO, U_PWM, U_I2C, U_UART };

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
    Port ports[MAX_UARTS];
};

Executor::Executor(const Config& c, ReplyFn r, RoomFn rm, void* x)
    : s(new State), cfg(c), replyFn(r), roomFn(rm), ctx(x) {
    if (cfg.i2cBuses > MAX_BUSES)
        cfg.i2cBuses = MAX_BUSES;
    if (cfg.uartPorts > MAX_UARTS)
        cfg.uartPorts = MAX_UARTS;
    dict = "nilka-ext " + std::to_string(VERSION) + "\nfw=" + cfg.firmware + "\nchip=" + cfg.chip + "\nmac=" + cfg.mac +
           "\nclock=1000000\nmtu=" + std::to_string(MAX_MTU) + "\ni2c=" + std::to_string(cfg.i2cBuses) +
           "\nuart=" + std::to_string(cfg.uartPorts) + "\npins=";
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

void Executor::begin() {
    for (int i = 0; i < cfg.pinCount; i++)
        pinMode(cfg.pins[i].gpio, INPUT);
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
    if (p.use == U_PWM)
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
        while (res < 14 && (80000000u >> (res + 1)) >= freq)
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
    p = PinState{};
    pinMode(gpio, INPUT);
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
    for (int b = 0; b < cfg.i2cBuses; b++)
        closeI2c(b);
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
    if (s->pins[gpio].use == U_I2C || s->pins[gpio].use == U_UART) {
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
    if (s->pins[gpio].use == U_I2C || s->pins[gpio].use == U_UART) {
        error(msg, E_BUSY, uint8_t(gpio));
        return false;
    }
    releasePin(uint8_t(gpio));
    s->pins[gpio].use = use;
    return true;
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
        if (p.use == U_PWM)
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
    default:
        error(id, E_UNSUPPORTED, 0);
    }
}

void Executor::poll() {
    runTimed();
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
