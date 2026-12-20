// extbridge — модуль розширення nilka на ESP32-C3 / ESP32-S3: виконує команди хоста (GPIO, ШІМ, АЦП, I2C, UART)
// з мітками часу свого годинника (мкс), сам опитує входи/АЦП і шле звіти. Протокол — docs/ext-protocol.md.
//
// Транспорти (сеанс один — за ким останнє H):
//   ESP-NOW — шифрований (LMK після сполучення); канал — як у хоста: без хоста 3 с — перебір каналів 1..13,
//             поки не почуємо його маяк.
//   USB CDC — кадри A5 5A (для перевірки з ПК: tools/exttool.py); інші байти — текстова консоль (help).
// Сполучення: утримати BOOT 2 с (або команда pair) — 60 с модуль шукає хост у режимі сполучення (кадр S),
//   відповідає O; ключ — X25519. Сполучення зберігається, щойно хост озветься шифрованим H.
// Світлодіод: швидко блимає — сполучення; спалах раз на секунду — шукає хост; горить — сеанс; спалах раз на 3 с — не сполучений.
// Хост мовчить 2 с — усі піни в безпечний стан (вхід), шини закриваються.
#include <Arduino.h>
#include <Preferences.h>
#include <SPI.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_mac.h>
#include <esp_now.h>
#include <esp_timer.h>
#include <esp_wifi.h>

#include "board.h"
#include "extcrypto.h"
#include "extexec.h"
#include "extlink.h"
#include "extproto.h"

using namespace extp;

#ifndef EXTBRIDGE_VERSION
#define EXTBRIDGE_VERSION "1.0"
#endif

namespace {

constexpr uint32_t HOST_TIMEOUT_MS = 2000; // без кадрів сеансу — безпечний стан
constexpr uint32_t SEARCH_AFTER_MS = 3000; // без хоста — шукати канал
constexpr uint32_t HOP_MS = 250;
constexpr uint32_t PAIR_MS = 60000;
constexpr uint32_t RTO_MS = 40;
constexpr size_t UART_CHUNK = 200;

inline uint32_t clock32() {
    return uint32_t(esp_timer_get_time());
}

TaskHandle_t loopTask = nullptr;
Preferences prefs;
uint8_t myMac[6];

// ------------------------------------------------------------------ журнал / консоль (USB)
void logf(const char* fmt, ...) {
    if (!Serial)
        return;
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    Serial.printf("[%lu] %s\r\n", (unsigned long)millis(), buf);
}

String macStr(const uint8_t* m) {
    char s[18];
    snprintf(s, sizeof s, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
    return s;
}

// ------------------------------------------------------------------ транспорт і сеанс
enum Tr : uint8_t { TR_NONE = 0, TR_USB = 1, TR_NOW = 2 };

void sendUsb(void*, const uint8_t* f, size_t n) {
    if (!Serial)
        return;
    uint8_t out[MAX_MTU + 6];
    Serial.write(out, wrapSerial(f, n, out));
}

struct Host {
    bool paired = false;
    uint8_t mac[6] = {};
    uint8_t lmk[16] = {};
} host;

void sendNow(void*, const uint8_t* f, size_t n) {
    if (host.paired)
        esp_now_send(host.mac, f, n);
}

void deliver(void* ctx, uint8_t id, const uint8_t* body, size_t len);

Link usbLink(MAX_MTU, RTO_MS, sendUsb, deliver, reinterpret_cast<void*>(TR_USB));
Link nowLink(MAX_MTU, RTO_MS, sendNow, deliver, reinterpret_cast<void*>(TR_NOW));
Tr owner = TR_NONE;
void ledOff();
bool sessionData = false; // у сеансі вже були дані (дубль H після цього — не скидає)
uint32_t lastRx = 0;

Link& link() {
    return owner == TR_USB ? usbLink : nowLink;
}

Link& linkOf(Tr t) {
    return t == TR_USB ? usbLink : nowLink;
}

// ------------------------------------------------------------------ виконавець
// spy: показувати в USB-консолі дані UART (> — хост пише в порт, < — прийшло з піна); консоль "spy on|off"
bool spy = true;

void spyUart(char dir, const uint8_t* b, size_t n) {
    if (!spy || n < 1)
        return;
    String s;
    s.reserve(n * 2 + 24);
    s += "[" + String(millis()) + "] uart" + String(b[0]) + " " + dir + " ";
    for (size_t i = 1; i < n; i++) {
        const uint8_t c = b[i];
        if (c == '\n')
            s += "\\n";
        else if (c == '\r')
            s += "\\r";
        else if (c >= 32 && c < 127)
            s += char(c);
        else {
            char h[5];
            snprintf(h, sizeof h, "\\x%02X", c);
            s += h;
        }
    }
    s += "\r\n";
    Serial.print(s);
}

bool execReply(void*, uint8_t id, const uint8_t* b, size_t n) {
    if (id == extp::M_UART_DATA)
        spyUart('<', b, n);
    return owner != TR_NONE && link().send(id, b, n);
}

size_t execRoom(void*) {
    return owner != TR_NONE ? link().room() : 0;
}

TwoWire* const WIRES[] = {
    &Wire,
#if I2C_BUSES > 1
    &Wire1,
#endif
};
SPIClass spi0(FSPI);
#if SPI_BUSES > 1
SPIClass spi1(HSPI);
#endif
SPIClass* const SPIS[] = {
    &spi0,
#if SPI_BUSES > 1
    &spi1,
#endif
};
HardwareSerial* const UARTS[] = {
    &Serial0,
    &Serial1,
#if UART_PORTS > 2
    &Serial2,
#endif
};

Executor* exec = nullptr;
esp_timer_handle_t wakeTimer;

void wakeCb(void*) {
    xTaskNotifyGive(loopTask);
}

void deliver(void* ctx, uint8_t id, const uint8_t* body, size_t len) {
    if (Tr(reinterpret_cast<uintptr_t>(ctx)) != owner)
        return;
    sessionData = true;
    if (id == extp::M_UART_WRITE)
        spyUart('>', body, len);
    exec->handle(id, body, len);
}

void shutdownAll() {
    exec->shutdown();
}

// ------------------------------------------------------------------ ESP-NOW, канал, сполучення
struct NowRx {
    uint8_t mac[6];
    uint8_t len;
    uint8_t data[MAX_MTU];
};
QueueHandle_t nowQueue;

void onNowRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
    if (len <= 0 || len > int(MAX_MTU))
        return;
    NowRx rx;
    memcpy(rx.mac, info->src_addr, 6);
    rx.len = uint8_t(len);
    memcpy(rx.data, data, size_t(len));
    xQueueSend(nowQueue, &rx, 0);
    xTaskNotifyGive(loopTask);
}

const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
uint8_t channel = 1;
uint32_t hostHeardAt = 0;
uint32_t hopAt = 0;

struct Pairing {
    bool active = false;
    uint32_t until = 0;
    bool offered = false; // відповіли комусь, чекаємо його H
    uint32_t offeredAt = 0;
    uint8_t mac[6] = {};
    uint8_t lmk[16] = {};
} pairing;

void setChannel(uint8_t ch) {
    channel = ch;
    esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
}

void setPeer(const uint8_t* mac, const uint8_t* lmk) {
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, mac, 6);
    p.channel = 0; // поточний
    p.ifidx = WIFI_IF_STA;
    if (lmk) {
        p.encrypt = true;
        memcpy(p.lmk, lmk, 16);
    }
    if (esp_now_is_peer_exist(mac))
        esp_now_mod_peer(&p);
    else
        esp_now_add_peer(&p);
}

void loadPairing() {
    host.paired = prefs.getBytes("host", host.mac, 6) == 6 && prefs.getBytes("lmk", host.lmk, 16) == 16;
    if (host.paired)
        setPeer(host.mac, host.lmk);
    const uint8_t ch = prefs.getUChar("ch", 1);
    setChannel(ch >= 1 && ch <= 13 ? ch : 1);
}

void startPairing() {
    pairing = Pairing{};
    pairing.active = true;
    pairing.until = millis() + PAIR_MS;
    logf("pairing: 60 s");
}

void stopPairing(bool restore) {
    if (pairing.offered && restore) {
        // недосполучений хост: повернути старий ключ (якщо це той самий) або прибрати
        if (host.paired && !memcmp(host.mac, pairing.mac, 6))
            setPeer(host.mac, host.lmk);
        else
            esp_now_del_peer(pairing.mac);
    }
    pairing.active = false;
    logf("pairing: off");
}

void forgetHost() {
    if (host.paired)
        esp_now_del_peer(host.mac);
    host = Host{};
    prefs.remove("host");
    prefs.remove("lmk");
    if (owner == TR_NOW) {
        shutdownAll();
        owner = TR_NONE;
    }
    logf("forgotten");
}

void handleSeek(const NowRx& rx) {
    // [S][ver][pub 32]
    if (rx.len < 34 || pairing.offered)
        return;
    KeyPair kp;
    uint8_t lmk[16];
    if (!genKey(kp) || !deriveLmk(kp, rx.data + 2, rx.mac, myMac, lmk)) {
        logf("pairing: crypto failed");
        return;
    }
    memcpy(pairing.mac, rx.mac, 6);
    memcpy(pairing.lmk, lmk, 16);
    pairing.offered = true;
    pairing.offeredAt = millis();
    hostHeardAt = millis(); // лишитися на цьому каналі
    // спершу ключ (H від хоста прийде вже шифрованим), потім пропозиція — broadcast, нешифрована
    setPeer(rx.mac, lmk);
    uint8_t o[2 + 6 + 32 + 16];
    Writer w(o, sizeof o);
    w.u8(K_OFFER);
    w.u8(VERSION);
    w.bytes(rx.mac, 6);
    w.bytes(kp.pub, 32);
    w.bytes(EXT_CHIP, strlen(EXT_CHIP));
    esp_now_send(BROADCAST, o, w.n);
    memset(&kp, 0, sizeof kp);
    logf("pairing: offer to %s, ch %u", macStr(rx.mac).c_str(), channel);
}

void handleFrame(Tr tr, const uint8_t* f, size_t n);

void onNowFrame(const NowRx& rx) {
    if (rx.len < 1)
        return;
    const uint8_t kind = rx.data[0];
    if (kind == K_SEEK) {
        if (pairing.active)
            handleSeek(rx);
        return;
    }
    const bool fromHost = host.paired && !memcmp(rx.mac, host.mac, 6);
    const bool fromPairing = pairing.offered && !memcmp(rx.mac, pairing.mac, 6);
    if (kind == K_BEACON) {
        // [B][ver][channel]: на сусідньому каналі кадри теж чути, але з втратами — перейти на канал хоста
        if (fromHost || fromPairing) {
            hostHeardAt = millis();
            if (rx.len >= 3 && rx.data[2] >= 1 && rx.data[2] <= 13 && rx.data[2] != channel) {
                logf("channel %u -> %u (host beacon)", channel, rx.data[2]);
                setChannel(rx.data[2]);
            }
        }
        return;
    }
    if (kind == K_HELLO && fromPairing) {
        // ключ підійшов (кадр розшифровано) — сполучення завершено
        host.paired = true;
        memcpy(host.mac, pairing.mac, 6);
        memcpy(host.lmk, pairing.lmk, 16);
        prefs.putBytes("host", host.mac, 6);
        prefs.putBytes("lmk", host.lmk, 16);
        pairing.offered = false;
        stopPairing(false);
        logf("paired with %s", macStr(host.mac).c_str());
    } else if (!fromHost) {
        return;
    }
    hostHeardAt = millis();
    if (prefs.getUChar("ch", 0) != channel)
        prefs.putUChar("ch", channel);
    handleFrame(TR_NOW, rx.data, rx.len);
}

// Скільки мс минуло від t; мітку могли поставити пізніше за ms (кадр оброблено в цьому ж проході) -> 0, не переповнення
int32_t since(uint32_t ms, uint32_t t) {
    const int32_t d = int32_t(ms - t);
    return d > 0 ? d : 0;
}

void manageChannel(uint32_t ms) {
    if (pairing.active && int32_t(ms - pairing.until) >= 0)
        stopPairing(true);
    if (pairing.offered && since(ms, pairing.offeredAt) > 5000) {
        // хост не підтвердив — шукати далі
        stopPairing(true);
        startPairing();
    }
    const bool searching = pairing.active ? !pairing.offered : (host.paired && since(ms, hostHeardAt) > int32_t(SEARCH_AFTER_MS));
    if (searching && ms - hopAt >= HOP_MS) {
        hopAt = ms;
        setChannel(channel >= 13 ? 1 : channel + 1);
    }
}

// ------------------------------------------------------------------ кадри
void handleFrame(Tr tr, const uint8_t* f, size_t n) {
    const uint32_t ms = millis();
    if (f[0] == K_HELLO) {
        if (n < 3)
            return;
        const uint8_t s = f[2];
        if (!(owner == tr && linkOf(tr).session() == s && sessionData)) {
            if (owner != TR_NONE)
                logf("session %u -> %s", s, tr == TR_USB ? "usb" : "esp-now");
            shutdownAll();
            linkOf(tr).reset(s);
            owner = tr;
            if (!pairing.active)
                ledOff(); // до першої команди хоста: далі світлодіод (C3) — його
            sessionData = false;
        }
        lastRx = ms;
        uint8_t wf[3] = {K_WELCOME, VERSION, s};
        (tr == TR_USB ? sendUsb : sendNow)(nullptr, wf, 3);
        return;
    }
    if (f[0] != K_DATA)
        return;
    if (tr != owner) {
        uint8_t rf[1] = {K_RESET};
        (tr == TR_USB ? sendUsb : sendNow)(nullptr, rf, 1);
        return;
    }
    if (linkOf(tr).receive(f, n, ms) == Link::Rx::BadSession) {
        uint8_t rf[1] = {K_RESET};
        (tr == TR_USB ? sendUsb : sendNow)(nullptr, rf, 1);
        return;
    }
    lastRx = ms;
}

// ------------------------------------------------------------------ консоль USB
Deframer deframer;
String line;

void console(const String& cmd) {
    if (cmd == "help") {
        Serial.print("extbridge " EXTBRIDGE_VERSION " (" EXT_CHIP ")\r\n"
                     "  status        стан, канал, сеанс\r\n"
                     "  pair          режим сполучення 60 с (так само — BOOT 2 с)\r\n"
                     "  forget        забути хост\r\n"
                     "  channel N     канал ESP-NOW 1..13\r\n"
                     "  dict          словник\r\n"
                     "  spy on|off    показувати дані UART (> хост пише, < прийшло з піна)\r\n"
                     "  reboot\r\n");
    } else if (cmd == "status") {
        Link& l = owner == TR_NONE ? nowLink : link();
        Serial.printf("mac %s, channel %u, host %s, pairing %s\r\n", macStr(myMac).c_str(), channel,
                      host.paired ? macStr(host.mac).c_str() : "-", pairing.active ? "on" : "off");
        Serial.printf("session %s %u, sent %lu resent %lu recv %lu dropped %lu\r\n",
                      owner == TR_USB ? "usb" : owner == TR_NOW ? "esp-now" : "none", l.session(),
                      (unsigned long)l.stats.sent, (unsigned long)l.stats.resent, (unsigned long)l.stats.received,
                      (unsigned long)l.stats.dropped);
    } else if (cmd == "pair") {
        startPairing();
    } else if (cmd == "forget") {
        forgetHost();
    } else if (cmd.startsWith("channel ")) {
        const int ch = cmd.substring(8).toInt();
        if (ch >= 1 && ch <= 13) {
            setChannel(uint8_t(ch));
            hostHeardAt = millis(); // не перескакувати одразу
        }
    } else if (cmd == "dict") {
        Serial.print(exec->dictionary().c_str());
    } else if (cmd == "spy on" || cmd == "spy off" || cmd == "spy") {
        if (cmd != "spy")
            spy = cmd == "spy on";
        Serial.printf("spy %s\r\n", spy ? "on" : "off");
    } else if (cmd == "reboot") {
        ESP.restart();
    } else if (cmd.length()) {
        Serial.print("? help\r\n");
    }
}

void pollUsb() {
    int budget = 512;
    while (budget-- > 0 && Serial.available() > 0) {
        const uint8_t b = uint8_t(Serial.read());
        const auto r = deframer.feed(b);
        if (r == Deframer::FRAME) {
            handleFrame(TR_USB, deframer.frame(), deframer.size());
        } else if (r == Deframer::TEXT) {
            if (b == '\r' || b == '\n') {
                if (line.length()) {
                    line.trim();
                    console(line);
                    line = "";
                }
            } else if (line.length() < 80 && b >= 32) {
                line += char(b);
            }
        }
    }
}

// ------------------------------------------------------------------ світлодіод, кнопка
// Є зв'язок з хостом — не горить. Інакше показує стан:
//                        C3 (синій)              S3 (RGB)
//   сполучення           швидко блимає           синій, швидко блимає
//   шукає свій хост      спалах раз на секунду   жовтий, плавно дихає
//   не сполучений        спалах раз на 3 с       червоний, спалах раз на 3 с
#if defined(STATUS_LED_RGB)
void led(uint32_t rgb) {
    static uint32_t last = ~0u;
    if (rgb == last)
        return;
    last = rgb;
    rgbLedWrite(STATUS_LED, rgb >> 16, (rgb >> 8) & 0xff, rgb & 0xff);
}

void ledOff() {
    led(0);
}

void ledState(uint32_t ms) {
    if (pairing.active)
        led((ms / 100) % 2 ? 0x000040 : 0);
    else if (host.paired) {
        const uint32_t t = ms % 2000, up = t < 1000 ? t : 2000 - t; // 0..1000..0
        const uint32_t k = up * up / 1000;                          // око бачить яскравість нелінійно
        led((48 * k / 1000) << 16 | (24 * k / 1000) << 8);
    } else
        led(ms % 3000 < 60 ? 0x300000 : 0);
}
#else
// Світлодіод є і в переліку пінів: щойно хост на зв'язку, ним керує хост, тож тут його більше не чіпаємо.
// Після сеансу shutdownAll() лишає пін входом (не горить) — тому на кожну зміну знову робимо його виходом.
void led(bool on) {
    static bool last = false;
    if (on == last)
        return;
    last = on;
    pinMode(STATUS_LED, OUTPUT);
    digitalWrite(STATUS_LED, on ? LOW : HIGH);
}

void ledOff() {
    led(false);
}

void ledState(uint32_t ms) {
    led(pairing.active ? (ms / 100) % 2 : ms % (host.paired ? 1000 : 3000) < 60);
}
#endif

void updateLed(uint32_t ms) {
    static bool ours = false;
    if (owner == TR_NONE || pairing.active) { // сполучення з кнопки видно і під час сеансу
        ours = true;
        ledState(ms);
    } else if (ours) {
        ours = false;
        ledOff();
    }
}

uint32_t bootDownAt = 0;

void pollButton(uint32_t ms) {
    const bool down = digitalRead(BOOT_BUTTON) == LOW;
    if (!down) {
        bootDownAt = 0;
        return;
    }
    if (!bootDownAt)
        bootDownAt = ms | 1;
    else if (bootDownAt != 1 && since(ms, bootDownAt) >= 2000) {
        bootDownAt = 1; // до відпускання
        if (!pairing.active)
            startPairing();
    }
}

} // namespace

void setup() {
    Serial.setTxTimeoutMs(0); // без ПК запис у USB не блокує
    Serial.begin(115200);
    loopTask = xTaskGetCurrentTaskHandle();
    pinMode(BOOT_BUTTON, INPUT_PULLUP);
    ledOff();

    esp_timer_create_args_t ta = {};
    ta.callback = wakeCb;
    ta.name = "ext at";
    esp_timer_create(&ta, &wakeTimer);

    prefs.begin("ext");
    nowQueue = xQueueCreate(16, sizeof(NowRx));
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_ps(WIFI_PS_NONE); // без сну радіо — інакше прийом із затримкою до сотень мс
    esp_read_mac(myMac, ESP_MAC_WIFI_STA);
    if (esp_now_init() != ESP_OK)
        logf("esp_now_init failed");
    esp_now_set_pmk(PMK);
    esp_now_register_recv_cb(onNowRecv);
    setPeer(BROADCAST, nullptr);
    loadPairing();
    Executor::Config ec{PINS, PIN_COUNT, WIRES, I2C_BUSES, SPIS, SPI_BUSES, UARTS, UART_PORTS, EXT_CHIP,
                        EXTBRIDGE_VERSION " " __DATE__, macStr(myMac).c_str()};
    exec = new Executor(ec, execReply, execRoom, nullptr);
    exec->begin();
    if (!host.paired)
        startPairing(); // новий модуль — одразу готовий до сполучення
    logf("extbridge " EXTBRIDGE_VERSION " " EXT_CHIP " %s", macStr(myMac).c_str());
}

void loop() {
    ulTaskNotifyTake(pdTRUE, 1); // будять ESP-NOW і таймер M_AT; інакше — щомілісекунди
    const uint32_t ms = millis();
    NowRx rx;
    while (xQueueReceive(nowQueue, &rx, 0) == pdTRUE)
        onNowFrame(rx);
    pollUsb();
    if (owner != TR_NONE && since(ms, lastRx) > int32_t(HOST_TIMEOUT_MS)) {
        logf("host lost: safe state");
        shutdownAll();
        owner = TR_NONE;
    }
    exec->poll();
    const int64_t t = exec->untilTimerUs(); // наступна подія M_AT — розбудити вчасно
    esp_timer_stop(wakeTimer);
    if (t >= 0)
        esp_timer_start_once(wakeTimer, t > 0 ? uint64_t(t) : 1);
    usbLink.poll(ms);
    nowLink.poll(ms);
    manageChannel(ms);
    pollButton(ms);
    updateLed(ms);
}
