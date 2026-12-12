// Команда ext — піни розширення (nilka::ext): модуль extbridge по ESP-NOW або власні піни плати.
#include "cmdutil.h"

namespace shell {

using namespace nilka;

namespace {

bool interrupted(Shell& sh) {
    return sh.interrupted && sh.interrupted();
}

int num(const std::string& s) {
    return int(strtol(s.c_str(), nullptr, 0));
}

std::string capsText(uint8_t c) {
    std::string s;
    if (c & ext::CAP_IN)
        s += "in ";
    if (c & ext::CAP_OUT)
        s += "out ";
    if (c & ext::CAP_ADC)
        s += "adc ";
    if (c & ext::CAP_PWM)
        s += "pwm ";
    if (c & ext::CAP_STRAP)
        s += "strapping ";
    if (!s.empty())
        s.pop_back();
    return s;
}

bool ok(Shell& sh, bool r) {
    if (!r)
        sh.fail("ext: %s\n", ext::lastError());
    return r;
}

void status(Shell& sh) {
    auto& o = sh.o();
    if (ext::hasLocal())
        o.printf("source:  %s\n", ext::source() == ext::Source::Local ? "local pins" : "module");
    o.printf("module:  %s, %s", ext::enabled() ? "on" : "off", ext::toString(ext::state()));
    if (ext::paired())
        o.printf(", paired %s", ext::pairedMac().c_str());
    o.printf("\n");
    const ext::LinkStats s = ext::stats();
    if (ext::state() != ext::State::Off)
        o.printf("link:    channel %d, rtt %s, frames sent %u resent %u received %u dropped %u\n", s.channel,
                 s.rttUs ? (std::to_string(s.rttUs / 1000.0).substr(0, 5) + " ms").c_str() : "-", unsigned(s.sent),
                 unsigned(s.resent), unsigned(s.received), unsigned(s.dropped));
    ext::Info i;
    if (ext::info(i))
        o.printf("device:  %s, firmware %s, %s; pins %u, i2c %d, uart %d\n", i.chip.c_str(), i.firmware.c_str(),
                 i.mac.c_str(), unsigned(i.pins.size()), i.i2c, i.uart);
    const char* e = ext::lastError();
    if (*e)
        o.printf("error:   %s\n", e);
}

void printEvents(Shell& sh, uint32_t ms) {
    const uint32_t t0 = os::millis();
    while (os::millis() - t0 < ms && !interrupted(sh)) {
        ext::Event e;
        bool any = false;
        while (ext::pollEvent(e)) {
            any = true;
            if (e.type == ext::Event::PinChange)
                sh.o().printf("%10.3f  pin %u = %u\n", e.time / 1e6, e.pin, e.value);
            else
                sh.o().printf("%10.3f  adc %u = %u mV\n", e.time / 1e6, e.pin, e.value);
        }
        if (!any)
            os::sleepMs(10);
    }
}

void cmdExt(Shell& sh, const Args& a) {
    const std::string c = a.size() > 1 ? a[1] : "status";
    auto arg = [&](size_t i, int def = -1) { return a.size() > i ? num(a[i]) : def; };
    auto& o = sh.o();
    if (c == "status") {
        status(sh);
    } else if (c == "on" || c == "off") {
        ext::setEnabled(c == "on");
    } else if (c == "pair") {
        const uint32_t before = ext::pairingCount();
        ext::startPairing();
        o.printf("pairing 60 s: hold BOOT on the module for 2 s (a new module is ready by itself). ^C to stop\n");
        const uint32_t t0 = os::millis();
        while (ext::state() == ext::State::Pairing && os::millis() - t0 < 61000 && !interrupted(sh))
            os::sleepMs(100);
        if (ext::state() == ext::State::Pairing)
            ext::stopPairing();
        if (ext::pairingCount() == before)
            return (void)sh.fail("ext: no module answered\n");
        o.printf("paired with %s, connecting...\n", ext::pairedMac().c_str());
        for (int i = 0; i < 50 && ext::state() != ext::State::Connected && !interrupted(sh); i++)
            os::sleepMs(100);
        status(sh);
    } else if (c == "forget") {
        ext::forget();
    } else if (c == "source") {
        if (a.size() < 3)
            return (void)usage(sh, a);
        if (!ext::hasLocal() && a[2] == "local")
            return (void)sh.fail("ext: this board has no extension pins\n");
        ext::setSource(a[2] == "local" ? ext::Source::Local : ext::Source::Module);
    } else if (c == "info" || c == "pins") {
        ext::Info i;
        if (!ext::info(i))
            return (void)sh.fail("ext: %s\n", *ext::lastError() ? ext::lastError() : "not connected");
        o.printf("%s, firmware %s, %s; i2c %d, uart %d\n", i.chip.c_str(), i.firmware.c_str(), i.mac.c_str(), i.i2c,
                 i.uart);
        for (const auto& p : i.pins)
            o.printf("  %-3u %-7s %s\n", p.gpio, p.name.c_str(), capsText(p.caps).c_str());
    } else if (c == "mode") {
        static const char* names[] = {"in", "out", "pullup", "pulldown", "od"};
        if (a.size() < 4)
            return (void)usage(sh, a);
        int m = -1;
        for (int i = 0; i < 5; i++)
            if (a[3] == names[i])
                m = i;
        if (m < 0)
            return (void)usage(sh, a);
        ok(sh, ext::pinMode(arg(2), ext::Mode(m), arg(4, 0)));
    } else if (c == "write") {
        if (a.size() < 4)
            return (void)usage(sh, a);
        ok(sh, ext::digitalWrite(arg(2), arg(3)));
    } else if (c == "read") {
        const int v = ext::digitalRead(arg(2));
        if (ok(sh, v >= 0))
            o.printf("%d\n", v);
    } else if (c == "pwm") {
        if (a.size() < 4)
            return (void)usage(sh, a);
        const float duty = a.size() > 4 ? float(atof(a[4].c_str())) / 100.0f : 0.5f;
        ok(sh, ext::pwm(arg(2), uint32_t(arg(3)), duty));
    } else if (c == "adc") {
        const int v = ext::adcRead(arg(2));
        if (ok(sh, v >= 0))
            o.printf("%d mV\n", v);
    } else if (c == "watch") {
        ok(sh, ext::watch(arg(2), arg(3, 10)));
    } else if (c == "stream") {
        ok(sh, ext::adcStream(arg(2), arg(3, 100)));
    } else if (c == "events") {
        printEvents(sh, uint32_t(arg(2, 10)) * 1000);
    } else if (c == "blink") {
        // перемикання за розкладом модуля: рівні проміжки, хоч би як ішли кадри
        const int pin = arg(2), n = arg(3, 10), ms = arg(4, 100);
        const uint64_t start = ext::micros() + 100000;
        for (int i = 0; i < n; i++)
            if (!ok(sh, ext::digitalWrite(pin, (i + 1) % 2, start + uint64_t(i) * ms * 1000)))
                break;
    } else if (c == "i2c") {
        if (a.size() < 5)
            return (void)usage(sh, a);
        if (a.size() > 5 && num(a[5]) == 0)
            ext::i2cEnd(arg(2));
        else
            ok(sh, ext::i2cBegin(arg(2), arg(3), arg(4), uint32_t(arg(5, 100000))));
    } else if (c == "scan") {
        const auto found = ext::i2cScan(arg(2, 0));
        if (found.empty() && *ext::lastError())
            return (void)sh.fail("ext: %s\n", ext::lastError());
        for (uint8_t x : found)
            o.printf("0x%02X ", x);
        o.printf(found.empty() ? "nothing found\n" : "\n");
    } else if (c == "xfer") {
        if (a.size() < 5)
            return (void)usage(sh, a);
        std::vector<uint8_t> wr;
        const std::string hex = a.size() > 5 ? a[5] : "";
        for (size_t i = 0; i + 1 < hex.size(); i += 2)
            wr.push_back(uint8_t(strtol(hex.substr(i, 2).c_str(), nullptr, 16)));
        const int nread = arg(4, 0);
        std::vector<uint8_t> rd(size_t(nread > 0 ? nread : 0));
        const int r = ext::i2cTransfer(arg(2), uint8_t(arg(3)), wr.data(), wr.size(), rd.data(), rd.size());
        if (r < 0)
            return (void)sh.fail("ext: %s\n", ext::lastError());
        if (r != 0)
            return (void)sh.fail("ext: i2c status %d\n", r);
        for (uint8_t x : rd)
            o.printf("%02X ", x);
        o.printf("\n");
    } else if (c == "uart") {
        if (a.size() < 6)
            return (void)usage(sh, a);
        if (num(a[5]) == 0)
            ext::uartEnd(arg(2));
        else
            ok(sh, ext::uartBegin(arg(2), arg(3), arg(4), uint32_t(arg(5))));
    } else if (c == "send") {
        if (a.size() < 4)
            return (void)usage(sh, a);
        std::string s;
        for (size_t i = 3; i < a.size(); i++)
            s += (i > 3 ? " " : "") + a[i];
        s += "\r\n";
        ok(sh, ext::uartWrite(arg(2), reinterpret_cast<const uint8_t*>(s.data()), s.size()) == s.size());
    } else if (c == "recv") {
        const int port = arg(2, 0);
        const uint32_t t0 = os::millis(), ms = uint32_t(arg(3, 2)) * 1000;
        uint8_t buf[128];
        while (os::millis() - t0 < ms && !interrupted(sh)) {
            const size_t n = ext::uartRead(port, buf, sizeof buf);
            if (n)
                o.write(reinterpret_cast<const char*>(buf), n);
            else
                os::sleepMs(10);
        }
    } else if (c == "shutdown") {
        ext::shutdown();
    } else {
        usage(sh, a);
    }
}

} // namespace

extern const Command EXT_COMMANDS[] = {
    {"ext",
     "ext [status|on|off|pair|forget|source local|module|info]\n"
     "  ext mode PIN in|out|pullup|pulldown|od [V] | write PIN V | read PIN | pwm PIN HZ [DUTY%]\n"
     "  ext adc PIN | watch PIN [MS] | stream PIN [MS] | events [SEC] | blink PIN [N] [MS]\n"
     "  ext i2c BUS SDA SCL [HZ] | scan [BUS] | xfer BUS ADDR NREAD [HEX]\n"
     "  ext uart PORT RX TX BAUD | send PORT TEXT | recv PORT [SEC] | shutdown",
     cmdExt},
};
extern const size_t EXT_COMMANDS_COUNT = sizeof(EXT_COMMANDS) / sizeof(EXT_COMMANDS[0]);

} // namespace shell
