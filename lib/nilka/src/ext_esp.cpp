#ifndef NILKA_SIM
// nilka::ext на ESP: ESP-NOW (радіо WiFi тримається увімкненим, без сну) і власні піни плати (NILKA_EXT_PINS).
#include <Arduino.h>
#include <HardwareSerial.h>
#include <SPI.h>
#include <Wire.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <esp_mac.h>
#include <esp_now.h>
#include <esp_timer.h>
#include <esp_wifi.h>

#include <cstring>

#include "config.h"
#include "ext_backend.h"
#include "extexec.h"
#include "wifi_sta.h"

namespace nilka {
namespace ext {
namespace backend {

uint64_t nowUs() {
    return uint64_t(esp_timer_get_time());
}

// ------------------------------------------------------------------ ESP-NOW
namespace {
os::Queue* rxq = nullptr;
os::Signal* wakeSig = nullptr;
bool nowUp = false;
const uint8_t BROADCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

void onRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
    if (len <= 0 || len > int(extp::MAX_MTU) || !rxq)
        return;
    Rx rx;
    memcpy(rx.mac, info->src_addr, 6);
    rx.len = uint8_t(len);
    memcpy(rx.data, data, size_t(len));
    rxq->send(&rx);
    if (wakeSig)
        wakeSig->give();
}

// Діагностика: доставка unicast (MAC-рівень: модуль на цьому каналі й прийняв кадр)
volatile uint32_t sentOk = 0, sentFail = 0;
uint32_t loggedAt = 0, loggedFail = 0;
void onSent(const esp_now_send_info_t* info, esp_now_send_status_t status) {
    (void)info;
    if (status == ESP_NOW_SEND_SUCCESS)
        sentOk = sentOk + 1;
    else
        sentFail = sentFail + 1;
}
} // namespace

bool radioStart(os::Signal* wake) {
    if (nowUp)
        return true;
    if (!rxq)
        rxq = new os::Queue(sizeof(Rx), 16);
    wakeSig = wake;
    wifi::holdRadio(true);
    if (esp_now_init() != ESP_OK) {
        wifi::holdRadio(false);
        os::log("[ext] esp_now_init failed\n");
        return false;
    }
    esp_now_set_pmk(extp::PMK);
    esp_now_register_recv_cb(onRecv);
    esp_now_register_send_cb(onSent);
    radioSetPeer(BROADCAST, nullptr);
    nowUp = true;
    return true;
}

void radioStop() {
    if (!nowUp)
        return;
    esp_now_unregister_recv_cb();
    esp_now_unregister_send_cb();
    esp_now_deinit();
    wifi::holdRadio(false);
    nowUp = false;
}

bool radioReceive(Rx& rx) {
    return rxq && rxq->receive(&rx);
}

void radioSend(const uint8_t mac[6], const uint8_t* f, size_t n) {
    if (!nowUp)
        return;
    const esp_err_t e = esp_now_send(mac, f, n);
    const uint32_t ms = uint32_t(esp_timer_get_time() / 1000);
    if ((e != ESP_OK || sentFail != loggedFail) && ms - loggedAt > 5000) {
        loggedAt = ms;
        loggedFail = sentFail;
        os::log("[ext] esp_now_send %s, delivered %u, failed %u\n", esp_err_to_name(e), unsigned(sentOk),
                unsigned(sentFail));
    }
}

void radioBroadcast(const uint8_t* f, size_t n) {
    if (nowUp)
        esp_now_send(BROADCAST, f, n);
}

void radioSetPeer(const uint8_t mac[6], const uint8_t* lmk) {
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, mac, 6);
    p.channel = 0; // поточний канал
    p.ifidx = WIFI_IF_STA;
    if (lmk) {
        p.encrypt = true;
        memcpy(p.lmk, lmk, 16);
    }
    const esp_err_t e = esp_now_is_peer_exist(mac) ? esp_now_mod_peer(&p) : esp_now_add_peer(&p);
    if (e != ESP_OK)
        os::log("[ext] set peer %02X:%02X:%02X:%02X:%02X:%02X%s: %s\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                lmk ? " (encrypted)" : "", esp_err_to_name(e));
}

void radioRemovePeer(const uint8_t mac[6]) {
    if (nowUp && esp_now_is_peer_exist(mac))
        esp_now_del_peer(mac);
}

int radioChannel() {
    uint8_t ch = 0;
    wifi_second_chan_t sc;
    if (esp_wifi_get_channel(&ch, &sc) != ESP_OK)
        return 0;
    return ch;
}

void radioPreferChannel(int ch) {
    if (ch < 1 || ch > 13)
        ch = 1;
    const wifi::State s = wifi::state();
    if (s == wifi::State::Connected || s == wifi::State::Connecting)
        return; // канал задає точка доступу
    esp_wifi_set_channel(uint8_t(ch), WIFI_SECOND_CHAN_NONE);
}

void ownMac(uint8_t mac[6]) {
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
}

bool genKey(extp::KeyPair& k) {
    return extp::genKey(k);
}

bool deriveLmk(const extp::KeyPair& mine, const uint8_t peerPub[32], const uint8_t hostMac[6],
               const uint8_t modMac[6], uint8_t lmk[16]) {
    return extp::deriveLmk(mine, peerPub, hostMac, modMac, lmk);
}

// ------------------------------------------------------------------ власні піни (Лілка)
#ifdef NILKA_EXT_PINS
namespace {
const extp::PinInfo LOCAL_PINS[] = NILKA_EXT_PINS;
TwoWire localWire(1); // Wire (0) — може бути зайнятий платою
TwoWire* const LOCAL_WIRES[] = {&localWire};
#ifdef NILKA_SD_SCK // картка — на своїй шині SPI3
constexpr int LOCAL_SPI_COUNT = 0; // SPI3 — картка, SPI2 — екран
SPIClass* const* const LOCAL_SPIS = nullptr;
#else
constexpr int LOCAL_SPI_COUNT = 1;
SPIClass localSpi(HSPI); // SPI3: SPI2 — екран і картка
SPIClass* const LOCAL_SPIS[] = {&localSpi};
#endif
#if NILKA_HAS_BTAUDIO
HardwareSerial* const LOCAL_UARTS[] = {&Serial2}; // UART1 — міст BT; той самий UART2, що й nilka::uart (Lua serial) — разом не можна
#else
HardwareSerial* const LOCAL_UARTS[] = {&Serial1}; // UART2 — nilka::uart (Lua serial)
#endif
#if NILKA_EXT_SHARED_SPI
// Ще один пристрій на SPI2 поруч з екраном (esp_lcd) і карткою (sdspi): чергу між ними веде сам spi_master
class DisplayBus : public extp::SharedSpi {
public:
    DisplayBus() : SharedSpi(NILKA_LCD_SCK, NILKA_LCD_MISO, NILKA_LCD_MOSI) {
    }
    bool begin(uint32_t freq, uint8_t mode) override {
        if (!tx) { // стек таску ext — у PSRAM, а DMA потрібна внутрішня пам'ять
            tx = static_cast<uint8_t*>(heap_caps_calloc(1, SIZE, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
            rx = static_cast<uint8_t*>(heap_caps_calloc(1, SIZE, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
        }
        if (!tx || !rx)
            return false;
        spi_device_interface_config_t c = {};
        c.mode = mode;
        c.clock_speed_hz = int(freq);
        c.spics_io_num = -1; // CS веде Executor
        c.queue_size = 1;
        return spi_bus_add_device(SPI2_HOST, &c, &dev) == ESP_OK;
    }
    void end() override {
        if (dev)
            spi_bus_remove_device(dev);
        dev = nullptr;
    }
    void acquire() override {
        spi_device_acquire_bus(dev, portMAX_DELAY);
    }
    void release() override {
        spi_device_release_bus(dev);
    }
    bool transfer(const uint8_t* wr, uint8_t* rd, size_t n) override {
        if (n > SIZE)
            return false;
        if (wr)
            memcpy(tx, wr, n);
        else
            memset(tx, 0, n);
        spi_transaction_t t = {};
        t.length = n * 8;
        t.tx_buffer = tx;
        t.rx_buffer = rd ? rx : nullptr;
        if (spi_device_polling_transmit(dev, &t) != ESP_OK)
            return false;
        if (rd)
            memcpy(rd, rx, n);
        return true;
    }

private:
    static constexpr size_t SIZE = 256; // крок — до 255 байтів
    spi_device_handle_t dev = nullptr;
    uint8_t *tx = nullptr, *rx = nullptr;
};
DisplayBus displayBus;
extp::SharedSpi* const SHARED_SPI = &displayBus;
#else
extp::SharedSpi* const SHARED_SPI = nullptr;
#endif
ReplyFn localReplyFn = nullptr;
extp::Executor* exec = nullptr;

bool execReply(void*, uint8_t id, const uint8_t* b, size_t n) {
    return localReplyFn && localReplyFn(id, b, n);
}

size_t execRoom(void*) {
    return 4096;
}
} // namespace

bool localSupported() {
    return true;
}

void localStart(ReplyFn reply) {
    localReplyFn = reply;
    if (exec)
        return;
    uint8_t m[6];
    esp_read_mac(m, ESP_MAC_WIFI_STA);
    char mac[18];
    snprintf(mac, sizeof mac, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
    extp::Executor::Config c{LOCAL_PINS, int(sizeof LOCAL_PINS / sizeof LOCAL_PINS[0]), LOCAL_WIRES, 1, LOCAL_SPIS, LOCAL_SPI_COUNT, LOCAL_UARTS, 1,
                             NILKA_BOARD_NAME, "nilka", mac, SHARED_SPI};
    exec = new extp::Executor(c, execReply, execRoom, nullptr);
    exec->begin();
}

void localHandle(uint8_t id, const uint8_t* body, size_t len) {
    if (exec)
        exec->handle(id, body, len);
}

void localPoll() {
    if (exec)
        exec->poll();
}

bool localPulsing() {
    return exec && exec->pulsing();
}

void localStop() {
    if (exec)
        exec->shutdown();
    delete exec;
    exec = nullptr;
}

int64_t localUntilTimerUs() {
    return exec ? exec->untilTimerUs() : -1;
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
int64_t localUntilTimerUs() {
    return -1;
}
#endif

} // namespace backend
} // namespace ext
} // namespace nilka
#endif
