// Виконавець повідомлень extbridge на ESP (Arduino): піни, ШІМ, АЦП, I2C, SPI, UART, M_AT, стеження, потоки АЦП.
// Спільний для модуля (extbridge) і власних пінів плати nilka (Лілка) — щоб поводились однаково.
// Не потокобезпечний: handle/poll/shutdown — з одного таску.
#pragma once

#if defined(ARDUINO)

#include <string>

#include "extproto.h"

class TwoWire;
class HardwareSerial;
class SPIClass;

namespace extp {

// Шина SPI, яку плата вже тримає для свого (екран, SD): додаємось до неї ще одним пристроєм. Займається лише від
// SO_SELECT до SO_DESELECT, тож лишити CS опущеним до наступного повідомлення тут не можна (SPI_BAD_OPS).
struct SharedSpi {
    const int sck, miso, mosi;
    SharedSpi(int c, int i, int o) : sck(c), miso(i), mosi(o) {}
    virtual ~SharedSpi() = default;
    virtual bool begin(uint32_t freq, uint8_t mode) = 0;
    virtual void end() = 0;
    virtual void acquire() = 0;
    virtual void release() = 0;
    virtual bool transfer(const uint8_t* wr, uint8_t* rd, size_t n) = 0; // wr nullptr — нулі, rd nullptr — не потрібне
};

class Executor {
public:
    struct Config {
        const PinInfo* pins;
        int pinCount;
        TwoWire* const* wires; // шини I2C
        int i2cBuses;
        SPIClass* const* spis;
        int spiBuses;
        HardwareSerial* const* uarts;
        int uartPorts;
        const char* chip;
        const char* firmware;
        std::string mac;
        SharedSpi* shared = nullptr;
    };
    using ReplyFn = bool (*)(void* ctx, uint8_t id, const uint8_t* body, size_t len); // false — немає місця
    using RoomFn = size_t (*)(void* ctx); // скільки байтів тіла ще влізе у відповіді

    Executor(const Config& cfg, ReplyFn reply, RoomFn room, void* ctx);
    ~Executor(); // спершу shutdown()
    Executor(const Executor&) = delete;
    Executor& operator=(const Executor&) = delete;
    void begin(); // усі піни — входи
    void handle(uint8_t id, const uint8_t* body, size_t len);
    void poll(); // M_AT, стеження, потоки АЦП, прийом UART; викликати часто (~1 мс)
    void shutdown(); // безпечний стан
    bool pulsing() const; // іде захоплення чи відтворення імпульсів — poll() потрібен щомілісекунди
    int64_t untilTimerUs() const; // мкс до найближчої події M_AT, -1 — немає
    const std::string& dictionary() const { return dict; }

private:
    struct State;
    State* s;
    Config cfg;
    ReplyFn replyFn;
    RoomFn roomFn;
    void* ctx;
    std::string dict;
    uint32_t pendingAt = 0;
    bool havePendingAt = false;

    const PinInfo* pinInfo(uint8_t gpio) const;
    bool reply(uint8_t id, const uint8_t* b, size_t n);
    void error(uint8_t msg, uint8_t code, uint8_t arg);
    void applyWrite(uint8_t gpio, uint8_t v);
    bool applyPwm(uint8_t gpio, uint32_t freq, uint16_t duty);
    bool schedule(bool has, uint32_t at, uint8_t msg, uint8_t pin, uint8_t value, uint32_t freq, uint16_t duty);
    void runTimed();
    void releasePin(uint8_t gpio);
    void idlePin(uint8_t gpio); // вхід — безпечний стан
    void closeI2c(int b);
    void closeSpi(int b);
    void spiDeselect(int b);
    bool ensurePulseBuf();
    void closePulse();
    void pollPulse();
    uint8_t runSpi(int b, const uint8_t* ops, size_t n, Writer& out);
    void closeUart(int u);
    bool claimable(uint8_t msg, uint8_t gpio, uint8_t need);
    bool claimBus(uint8_t msg, int gpio, uint8_t use);
};

} // namespace extp

#endif
