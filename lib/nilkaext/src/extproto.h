// Протокол модуля розширення nilka (extbridge): спільний для хоста (nilka) і модуля (ESP32-C3/S3).
// Ідея — як у Klipper: уся логіка на хості, модуль — виконавець з власним годинником (мкс), команди
// можуть мати мітку часу (M_AT), опитування входів/АЦП робить сам модуль і шле звіти.
// Опис — docs/ext-protocol.md. Без залежностей (лише std), щоб збиратись і в симуляторі.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace extp {

constexpr uint8_t VERSION = 1;
constexpr size_t MAX_MTU = 250; // ESP-NOW v1
constexpr size_t HDR = 4;       // кадр даних: kind, session, seq, ack

// Перший байт кадру.
enum Kind : uint8_t {
    K_DATA = 'D',    // надійний кадр: [D][session][seq][ack] + повідомлення [id][len][тіло]...; без повідомлень — лише ack
    K_HELLO = 'H',   // хост -> модуль: [H][version][session] — новий сеанс (модуль скидає піни і лічильники)
    K_WELCOME = 'W', // модуль -> хост: [W][version][session]
    K_RESET = 'R',   // модуль -> хост: [R] — невідомий сеанс, почни з H
    K_BEACON = 'B',  // хост, broadcast ESP-NOW: [B][version][channel] — «я тут» (модуль шукає канал)
    K_SEEK = 'S',    // хост у режимі сполучення, broadcast: [S][version][pub 32]
    K_OFFER = 'O',   // модуль у режимі сполучення, broadcast: [O][version][host mac 6][pub 32][chip...]
};

// Повідомлення (id). Тіла — little-endian; pin — номер GPIO модуля.
enum Msg : uint8_t {
    // хост -> модуль
    M_IDENTIFY = 0x01,    // u16 offset                        -> M_IDENTIFY_R
    M_CLOCK = 0x02,       // u8 tag                            -> M_CLOCK_R
    M_AT = 0x03,          // u32 clock (мкс модуля, молодші 32 біти): наступне повідомлення (PIN_WRITE, PWM) — у цей момент
    M_SHUTDOWN = 0x04,    // усі піни — у безпечний стан (вхід), шини закрити
    M_PIN_MODE = 0x10,    // u8 pin, u8 mode (PinMode), u8 value (початкове для виходу)
    M_PIN_WRITE = 0x11,   // u8 pin, u8 value
    M_PIN_READ = 0x12,    // u8 pin, u8 tag                    -> M_PIN_VALUE
    M_PIN_WATCH = 0x13,   // u8 pin, u8 debounce_ms (0 — не стежити)  -> M_PIN_EVENT при зміні
    M_PWM = 0x18,         // u8 pin, u32 freq_hz (0 — вимкнути), u16 duty (0..65535)
    M_ADC_READ = 0x20,    // u8 pin, u8 tag                    -> M_ADC_VALUE
    M_ADC_STREAM = 0x21,  // u8 pin, u16 period_ms (0 — стоп)  -> M_ADC_REPORT
    M_I2C_SETUP = 0x30,   // u8 bus, u8 sda, u8 scl, u32 freq (0 — закрити)
    M_I2C_XFER = 0x31,    // u8 bus, u8 tag, u8 addr, u8 nread, байти запису...  -> M_I2C_RESULT
    M_UART_SETUP = 0x40,  // u8 port, u8 rx, u8 tx, u32 baud (0 — закрити), u8 cfg (UartCfg)
    M_UART_WRITE = 0x41,  // u8 port, байти...
    M_SPI_SETUP = 0x50,   // u8 bus, u8 sck, u8 miso, u8 mosi (255 — немає), u32 freq (0 — закрити), u8 mode (0..3)
    M_SPI_XFER = 0x51,    // u8 bus, u8 tag, кроки (SpiOp)...  -> M_SPI_RESULT
    M_PULSE_SEND = 0x60,  // u8 pin, u8 first_level, u16 count, u16 repeat, u32 gap_us, u32 carrier_hz (0 — без несучої), u8 duty_% —
                          // відтворити перші count тривалостей з M_PULSE_LOAD
    M_PULSE_CAPTURE = 0x61, // u8 pin, u16 idle_gap_us, u16 min_us, u16 timeout_ms, u16 max_edges -> M_PULSE_REPORT
    M_PULSE_STOP = 0x62,  // u8 pin: скасувати захоплення / відтворення
    M_PULSE_LOAD = 0x63,  // u16 offset, u16 durations... — тривалості для M_PULSE_SEND (шматками, від 0)
    M_PULSE_IN = 0x64,    // u8 pin, u8 level (0 / 1 — почати з такого рівня, 2 — з будь-якого), u16 count, u16 timeout_ms, u8 trigger
                          // (255 — немає; пін, на який спершу дати 1 на PULSE_TRIGGER_US)  -> M_PULSE_IN_R
    // модуль -> хост
    M_IDENTIFY_R = 0x81,  // u16 offset, u16 total, текст словника (шматок)
    M_CLOCK_R = 0x82,     // u8 tag, u64 clock_us
    M_PIN_VALUE = 0x92,   // u8 tag, u8 pin, u8 value
    M_PIN_EVENT = 0x93,   // u8 pin, u8 value, u32 clock (коли змінився)
    M_ADC_VALUE = 0xA0,   // u8 tag, u8 pin, u16 mV
    M_ADC_REPORT = 0xA1,  // u8 pin, u32 clock, u16 mV
    M_I2C_RESULT = 0xB1,  // u8 tag, u8 status (I2cStatus), прочитані байти...
    M_UART_DATA = 0xC1,   // u8 port, байти...
    M_SPI_RESULT = 0xD1,  // u8 tag, u8 status (SpiStatus), прийняте кроками XFER і READ підряд
    M_PULSE_REPORT = 0xC2, // u8 pin, u16 offset, u16 total, u8 first_level, u16 durations... (шматками; total 0 — нічого)
    M_PULSE_IN_R = 0xC3,  // u8 pin, u16 offset, u16 total, u8 first_level, u32 durations... (шматками; total менший за count — вийшов час)
    M_ERROR = 0xF0,       // u8 msg id, u8 code (Err), u8 arg (pin/port/tag)
};

enum PinMode : uint8_t { PM_INPUT = 0, PM_OUTPUT = 1, PM_PULLUP = 2, PM_PULLDOWN = 3, PM_OPEN_DRAIN = 4 };

// UART cfg: біти 0-1 — біти даних (5 + n), 2-3 — парність (0 немає, 1 even, 2 odd), 4 — 2 стоп-біти. 8N1 = 3.
constexpr uint8_t UART_8N1 = 3;

enum I2cStatus : uint8_t { I2C_OK = 0, I2C_TOO_LONG = 1, I2C_NACK_ADDR = 2, I2C_NACK_DATA = 3, I2C_ERROR = 4,
                           I2C_TIMEOUT = 5, I2C_NOT_SETUP = 6 };

// Кроки M_SPI_XFER: модуль виконує їх підряд, без радіо між ними. CS — будь-який вихід, активний нулем; сам не знімається,
// тож довгий обмін можна продовжити наступним повідомленням. Помилка — CS угору, решту кроків пропущено.
enum SpiOp : uint8_t {
    SO_SELECT = 1,   // u8 cs — опустити
    SO_DESELECT = 2, // підняти
    SO_XFER = 3,     // u8 n, n байтів — передати; стільки ж прийнятих — у відповідь
    SO_WRITE = 4,    // u8 n, n байтів — передати, прийняте відкинути
    SO_READ = 5,     // u8 n — прийняти n байтів (передаючи 0)
    SO_DELAY = 6,    // u16 мкс
    SO_PIN = 7,      // u8 pin, u8 value (CE nRF24)
    SO_WAIT = 8,     // u8 pin, u8 value, u16 мкс — чекати рівня (MISO шини — теж: готовність CC1101); вийшов час — SPI_TIMEOUT
};

enum SpiStatus : uint8_t { SPI_OK = 0, SPI_NOT_SETUP = 1, SPI_BAD_OPS = 2, SPI_BAD_PIN = 3, SPI_TIMEOUT = 4 };

// Імпульси (пульти 433 МГц, ІЧ): тривалості у мкс, рівень чергується (перша — first_level). Захоплення й відтворення —
// на модулі (RMT, тик 1 мкс): через радіо такі таймінги не витримати. Несуча (ІЧ — 36-40 кГц) заповнює рівень 1.
constexpr uint16_t PULSE_MAX_US = 32767;       // межа одного символа RMT (15 біт, тик 1 мкс)
constexpr size_t PULSE_CHUNK = (MAX_MTU - HDR - 2 - 6) / 2; // тривалостей в одному M_PULSE_REPORT
constexpr size_t PULSE_LOAD_CHUNK = (MAX_MTU - HDR - 2 - 2) / 2; // тривалостей в одному M_PULSE_LOAD
constexpr size_t PULSE_MAX_SEND = 600; // тривалостей у кадрі M_PULSE_SEND (кондиціонери — до ~580)

// M_PULSE_IN: рівно count тривалостей від першого краю, тиші не чекає (pulseIn, ШІМ, тахометр). Рахує переривання GPIO: похибка —
// кілька мкс, зате імпульс будь-якої довжини й підтяжка піна лишається.
constexpr size_t PULSE_IN_MAX = 200;
constexpr size_t PULSE_IN_CHUNK = (MAX_MTU - HDR - 2 - 6) / 4;
constexpr uint32_t PULSE_TRIGGER_US = 10;

constexpr uint32_t SPI_MAX_WAIT_US = 100000; // сума SO_DELAY і SO_WAIT в одному повідомленні
constexpr uint32_t SPI_MIN_HZ = 10000; // повільніше — повне повідомлення надовго зайняло б модуль
constexpr size_t SPI_MAX_OPS = MAX_MTU - HDR - 2 - 2;   // байтів кроків (bus, tag)
constexpr size_t SPI_MAX_READ = MAX_MTU - HDR - 2 - 2;  // байтів у відповіді (tag, status)

// Один крок послідовності
struct SpiStep {
    uint8_t op = 0, pin = 0, value = 0, n = 0;
    uint16_t us = 0;
    const uint8_t* data = nullptr;
};
struct Reader;
bool spiNext(Reader& r, SpiStep& s);                        // false — кінець або обірваний крок (r.ok)
bool spiValid(const uint8_t* ops, size_t n, size_t* nread); // усе ціле, влізе у відповідь і в SPI_MAX_WAIT_US

enum Err : uint8_t {
    E_BAD_PIN = 1,      // немає такого піна / не вміє цього
    E_BAD_ARG = 2,
    E_BUSY = 3,         // пін зайнятий шиною
    E_UNSUPPORTED = 4,  // невідоме повідомлення
    E_OVERFLOW = 5,     // буфер повний (UART TX, черга таймерів)
    E_LATE = 6,         // M_AT у минулому — виконано одразу
    E_NOT_SETUP = 7,    // шина/порт не налаштовані
};

// Літери можливостей піна у словнику (рядок "pins=0:ioap 1:ioap 2:io!..."):
//   i — вхід, o — вихід, a — АЦП, p — ШІМ, ! — strapping (впливає на завантаження).
// Будь-який пін з i+o годиться для I2C/SPI/UART (матриця GPIO). Необов'язковий рядок "names=48:P3 47:P4" — підписи на платі.
enum : uint8_t { CAP_IN = 1, CAP_OUT = 2, CAP_ADC = 4, CAP_PWM = 8, CAP_STRAP = 16 };
// Лише для виконавця (у словник не йдуть): пін спільної шини плати (extexec.h SharedSpi) — окремо недоступний;
// у спокої — підтягнутий угору (CS пристрою на такій шині)
enum : uint8_t { CAP_SHARED = 32, CAP_IDLE_UP = 64 };

struct PinInfo {
    uint8_t gpio;
    uint8_t caps;
    const char* name; // підпис на платі або nullptr
};

// --- кодування тіл
struct Writer {
    uint8_t* p;
    size_t cap;
    size_t n = 0;
    bool ok = true;
    Writer(uint8_t* buf, size_t c) : p(buf), cap(c) {}
    void u8(uint8_t v) {
        if (n + 1 > cap) {
            ok = false;
            return;
        }
        p[n++] = v;
    }
    void u16(uint16_t v) { u8(uint8_t(v)), u8(uint8_t(v >> 8)); }
    void u32(uint32_t v) { u16(uint16_t(v)), u16(uint16_t(v >> 16)); }
    void u64(uint64_t v) { u32(uint32_t(v)), u32(uint32_t(v >> 32)); }
    void bytes(const void* d, size_t len) {
        if (n + len > cap) {
            ok = false;
            return;
        }
        if (len)
            memcpy(p + n, d, len);
        n += len;
    }
};

struct Reader {
    const uint8_t* p;
    size_t n;
    size_t i = 0;
    bool ok = true;
    Reader(const uint8_t* d, size_t len) : p(d), n(len) {}
    uint8_t u8() {
        if (i + 1 > n) {
            ok = false;
            return 0;
        }
        return p[i++];
    }
    uint16_t u16() {
        uint16_t a = u8();
        return uint16_t(a | uint16_t(u8()) << 8);
    }
    uint32_t u32() {
        uint32_t a = u16();
        return a | uint32_t(u16()) << 16;
    }
    uint64_t u64() {
        uint64_t a = u32();
        return a | uint64_t(u32()) << 32;
    }
    size_t left() const { return n - i; }
    const uint8_t* rest(size_t* len) {
        *len = n - i;
        const uint8_t* r = p + i;
        i = n;
        return r;
    }
};

// --- послідовна лінія (USB CDC, UART): A5 5A <len u16> <кадр> <crc16-ccitt u16 від кадру>
// Байти поза кадрами — текст (журнал/консоль модуля).
uint16_t crc16(const uint8_t* d, size_t n);
size_t wrapSerial(const uint8_t* frame, size_t n, uint8_t* out); // out: n + 6 байт; повертає довжину

class Deframer {
public:
    enum Result { TEXT = -1, MORE = 0, FRAME = 1 };
    Result feed(uint8_t b); // TEXT — байт не з кадру (журнал)
    const uint8_t* frame() const { return buf; }
    size_t size() const { return len; }
    uint32_t errors = 0;

private:
    int st = 0;
    size_t len = 0, got = 0;
    uint16_t crc = 0;
    uint8_t buf[MAX_MTU];
};

} // namespace extp
