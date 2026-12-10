// btbridge — прошивка співпроцесора Knob (ESP32-U4WDH): A2DP-джерело. PCM від ESP32-S3 по UART -> SBC -> BT-колонка.
//
// Зв'язок із S3 (UART1, 3 Мбод): кадри  A5 5A <тип> <довжина: 2 байти LE> <дані> <сума байтів даних, 1 байт>
//   S3 -> міст:  'C' — текстова команда (як у консолі), 'P' — PCM 44100 Гц, стерео, 16 біт LE
//   міст -> S3:  'E' — подія (текстовий рядок), 'G' — дозвіл надіслати ще N байт PCM (uint32 LE)
// PCM надсилається лише в межах дозволів (кредитів): міст видає їх, коли в буфері є місце, і лише поки йде звук на колонку.
//
// Команди (UART1 або консоль UART0 115200):
//   scan                — пошук аудіопристроїв ~10 с: події "found <адреса> <rssi> <ім'я>", потім "scan done"
//   connect [адреса]    — підключитися (без адреси — до останньої); адреса запам'ятовується, далі автопідключення
//   disconnect, forget  — відключитися / забути колонку (без автопідключення)
//   tone [гц|off]       — тестовий тон, коли від S3 нічого не приходить
//   status              — подія "state <idle|connecting|connected|streaming> [адреса]"
#include <Arduino.h>
#include <Preferences.h>
#include <esp_a2dp_api.h>
#include <esp_a2dp_legacy_api.h>
#include <esp_bt.h>
#include <esp_bt_device.h>
#include <esp_bt_main.h>
#include <esp_gap_bt_api.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstring>

namespace {

// Схема V2, аркуш ESP32-CHIP
constexpr int LINK_RX = 18; // <- S3 GPIO38 (TX)
constexpr int LINK_TX = 23; // -> S3 GPIO48 (RX)
constexpr int DAC_XSMT = 32; // «mute» ЦАП: 1 — звук (у навушники грає S3 через перемикач CH445P)
constexpr uint32_t LINK_BAUD = 3000000; // стерео 44.1 кГц — ~1.8 Мбіт/с
constexpr uint32_t RECONNECT_MS = 8000;

// --- кільцевий буфер PCM (один писач — loop, один читач — BT-таск)
constexpr size_t RING = 32 * 1024; // ~185 мс
constexpr uint32_t TARGET = 6 * 1024; // скільки наперед тримати (~35 мс): більше — більша затримка звуків (у іграх помітно)
uint8_t ring[RING];
std::atomic<uint32_t> head{0}, tail{0}; // лічильники байтів (переповнення uint32 — не страшно, різниця коректна)
std::atomic<uint32_t> granted{0}; // дозволено S3, але ще не отримано

uint32_t ringUsed() {
    return head.load() - tail.load();
}

void ringPut(const uint8_t* p, size_t n) {
    uint32_t h = head.load();
    const size_t space = RING - (h - tail.load());
    if (n > space)
        n = space; // S3 вийшов за кредит — зайве відкидаємо
    for (size_t i = 0; i < n; i++)
        ring[(h + i) % RING] = p[i];
    head.store(h + uint32_t(n));
}

size_t ringGet(uint8_t* p, size_t n) {
    const uint32_t t = tail.load();
    const size_t used = head.load() - t;
    if (n > used)
        n = used;
    for (size_t i = 0; i < n; i++)
        p[i] = ring[(t + i) % RING];
    tail.store(t + uint32_t(n));
    return n;
}

// --- стан
enum class State { Idle, Connecting, Connected, Streaming };
std::atomic<State> state{State::Idle};
std::atomic<bool> scanning{false};
esp_bd_addr_t peer = {};
bool hasPeer = false;
bool autoOn = true; // автопідключення; disconnect вимикає (у NVS), connect вмикає
uint32_t lastAttempt = 0;
std::atomic<uint32_t> toneHz{0};
uint32_t tonePhase = 0;
uint32_t underruns = 0;
Preferences prefs;
SemaphoreHandle_t linkMtx;

const char* stateName(State s) {
    switch (s) {
        case State::Connecting:
            return "connecting";
        case State::Connected:
            return "connected";
        case State::Streaming:
            return "streaming";
        default:
            return "idle";
    }
}

void addrStr(const uint8_t* a, char* out) {
    sprintf(out, "%02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5]);
}

bool parseAddr(const char* s, esp_bd_addr_t out) {
    unsigned v[6];
    if (sscanf(s, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6)
        return false;
    for (int i = 0; i < 6; i++)
        out[i] = uint8_t(v[i]);
    return true;
}

// --- зв'язок із S3
void sendFrame(uint8_t type, const void* data, size_t n) {
    uint8_t h[5] = {0xA5, 0x5A, type, uint8_t(n), uint8_t(n >> 8)};
    uint8_t sum = 0;
    for (size_t i = 0; i < n; i++)
        sum += static_cast<const uint8_t*>(data)[i];
    xSemaphoreTake(linkMtx, portMAX_DELAY);
    Serial1.write(h, 5);
    Serial1.write(static_cast<const uint8_t*>(data), n);
    Serial1.write(sum);
    xSemaphoreGive(linkMtx);
}

void event(const char* fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    Serial.printf("[ev] %s\n", buf);
    sendFrame('E', buf, size_t(n < 0 ? 0 : n >= int(sizeof(buf)) ? sizeof(buf) - 1 : n));
}

void setState(State s) {
    state = s;
    char a[18] = "";
    if (hasPeer)
        addrStr(peer, a);
    event("state %s %s", stateName(s), a);
    if (s != State::Streaming) { // кредити й залишки — лише для живого потоку
        granted = 0;
        tail.store(head.load());
    }
}

// --- Bluetooth
void connectPeer() {
    if (!hasPeer || scanning)
        return;
    lastAttempt = millis();
    state = State::Connecting;
    esp_a2d_source_connect(peer);
}

void gapCb(esp_bt_gap_cb_event_t ev, esp_bt_gap_cb_param_t* p) {
    switch (ev) {
        case ESP_BT_GAP_DISC_RES_EVT: {
            uint32_t cod = 0;
            int rssi = 0;
            char name[64] = "";
            for (int i = 0; i < p->disc_res.num_prop; i++) {
                const esp_bt_gap_dev_prop_t& pr = p->disc_res.prop[i];
                if (pr.type == ESP_BT_GAP_DEV_PROP_COD) {
                    cod = *static_cast<uint32_t*>(pr.val);
                } else if (pr.type == ESP_BT_GAP_DEV_PROP_RSSI) {
                    rssi = *static_cast<int8_t*>(pr.val);
                } else if (pr.type == ESP_BT_GAP_DEV_PROP_BDNAME && !name[0]) {
                    const int n = pr.len < int(sizeof(name)) - 1 ? pr.len : int(sizeof(name)) - 1;
                    memcpy(name, pr.val, size_t(n));
                    name[n] = 0;
                } else if (pr.type == ESP_BT_GAP_DEV_PROP_EIR && !name[0]) {
                    uint8_t len = 0;
                    uint8_t* d = esp_bt_gap_resolve_eir_data(static_cast<uint8_t*>(pr.val), ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &len);
                    if (!d)
                        d = esp_bt_gap_resolve_eir_data(static_cast<uint8_t*>(pr.val), ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &len);
                    if (d) {
                        len = len < sizeof(name) - 1 ? len : sizeof(name) - 1;
                        memcpy(name, d, len);
                        name[len] = 0;
                    }
                }
            }
            if (esp_bt_gap_get_cod_major_dev(cod) != ESP_BT_COD_MAJOR_DEV_AV)
                break; // лише аудіо/відео (колонки, навушники)
            char a[18];
            addrStr(p->disc_res.bda, a);
            event("found %s %d %s", a, rssi, name[0] ? name : "?");
            break;
        }
        case ESP_BT_GAP_DISC_STATE_CHANGED_EVT:
            if (p->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED && scanning) {
                scanning = false;
                event("scan done");
            }
            break;
        case ESP_BT_GAP_AUTH_CMPL_EVT:
            if (p->auth_cmpl.stat != ESP_BT_STATUS_SUCCESS)
                event("auth failed %d", p->auth_cmpl.stat);
            break;
        case ESP_BT_GAP_PIN_REQ_EVT: { // старі колонки без SSP — типовий PIN
            esp_bt_pin_code_t pin = {'0', '0', '0', '0'};
            esp_bt_gap_pin_reply(p->pin_req.bda, true, 4, pin);
            break;
        }
        case ESP_BT_GAP_CFM_REQ_EVT:
            esp_bt_gap_ssp_confirm_reply(p->cfm_req.bda, true);
            break;
        default:
            break;
    }
}

void a2dCb(esp_a2d_cb_event_t ev, esp_a2d_cb_param_t* p) {
    switch (ev) {
        case ESP_A2D_CONNECTION_STATE_EVT:
            if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
                if (!autoOn && state != State::Connecting) {
                    // колонка сама підключилась, а користувач відключив — не приймаємо
                    esp_a2d_source_disconnect(p->conn_stat.remote_bda);
                    break;
                }
                memcpy(peer, p->conn_stat.remote_bda, sizeof(peer));
                hasPeer = true;
                prefs.putBytes("peer", peer, sizeof(peer));
                setState(State::Connected);
                esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY);
            } else if (p->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
                lastAttempt = millis();
                setState(State::Idle);
            }
            break;
        case ESP_A2D_MEDIA_CTRL_ACK_EVT:
            if (p->media_ctrl_stat.cmd == ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY && p->media_ctrl_stat.status == ESP_A2D_MEDIA_CTRL_ACK_SUCCESS)
                esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_START);
            break;
        case ESP_A2D_AUDIO_STATE_EVT:
            if (p->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED)
                setState(State::Streaming);
            else if (state == State::Streaming)
                setState(State::Connected);
            break;
        default:
            break;
    }
}

// BT-таск просить PCM (44100, стерео, 16 біт). Бракує — тиша або тестовий тон.
int32_t dataCb(uint8_t* buf, int32_t len) {
    if (!buf || len <= 0)
        return 0;
    const size_t got = ringGet(buf, size_t(len));
    if (got < size_t(len)) {
        const uint32_t hz = toneHz;
        auto* s = reinterpret_cast<int16_t*>(buf + (got & ~3u));
        const size_t frames = (size_t(len) - (got & ~3u)) / 4;
        if (hz) {
            const uint32_t inc = uint32_t(double(hz) * 4294967296.0 / 44100);
            for (size_t i = 0; i < frames; i++, tonePhase += inc)
                s[i * 2] = s[i * 2 + 1] = int16_t(std::sin(tonePhase * 1.4629180792671596e-9) * 8000);
        } else {
            memset(s, 0, frames * 4);
            if (got)
                underruns++;
        }
    }
    return len;
}

bool btOk = false;

bool check(esp_err_t e, const char* what) {
    if (e != ESP_OK)
        event("error %s: %s", what, esp_err_to_name(e));
    return e == ESP_OK;
}

void btBegin() {
    esp_bt_controller_mem_release(ESP_BT_MODE_BLE);
    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    cfg.mode = ESP_BT_MODE_CLASSIC_BT;
    if (!check(esp_bt_controller_init(&cfg), "controller init") || !check(esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT), "controller enable"))
        return;
    if (!check(esp_bluedroid_init(), "bluedroid init") || !check(esp_bluedroid_enable(), "bluedroid enable"))
        return;
    esp_bt_gap_register_callback(gapCb);
    esp_bt_gap_set_device_name("nilka");
    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_NONE;
    esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &iocap, sizeof(iocap));
    esp_bt_pin_code_t pin = {'0', '0', '0', '0'};
    esp_bt_gap_set_pin(ESP_BT_PIN_TYPE_FIXED, 4, pin);
    esp_a2d_register_callback(a2dCb);
    esp_a2d_source_register_data_callback(dataCb);
    if (!check(esp_a2d_source_init(), "a2dp init"))
        return;
    esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
    btOk = true;
    const uint8_t* a = esp_bt_dev_get_address();
    char as[18] = "?";
    if (a)
        addrStr(a, as);
    event("bt ok %s", as);
}

// --- команди
void command(char* line) {
    char* arg = strchr(line, ' ');
    if (arg)
        *arg++ = 0;
    if (!strcmp(line, "scan")) {
        if (state == State::Connecting)
            esp_a2d_source_disconnect(peer);
        if (!btOk) {
            event("error bt not ready");
            event("scan done");
            return;
        }
        scanning = true;
        if (!check(esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 8, 0), "discovery")) { // 8 x 1.28 с
            scanning = false;
            event("scan done");
        }
    } else if (!strcmp(line, "connect")) {
        if (arg && *arg) {
            if (!parseAddr(arg, peer)) {
                event("error bad address");
                return;
            }
            hasPeer = true;
        }
        if (!hasPeer) {
            event("error no speaker");
            return;
        }
        if (!autoOn) {
            autoOn = true;
            prefs.putBool("auto", true);
        }
        if (scanning) {
            esp_bt_gap_cancel_discovery();
            scanning = false;
        }
        connectPeer();
    } else if (!strcmp(line, "disconnect")) {
        if (hasPeer)
            esp_a2d_source_disconnect(peer);
        autoOn = false; // до наступного connect — без автопідключення (і вхідні від колонки відхиляємо)
        prefs.putBool("auto", false);
    } else if (!strcmp(line, "forget")) {
        if (hasPeer)
            esp_a2d_source_disconnect(peer);
        hasPeer = false;
        prefs.remove("peer");
        event("forgotten");
    } else if (!strcmp(line, "tone")) {
        toneHz = (!arg || !*arg) ? 440 : (!strcmp(arg, "off") ? 0 : uint32_t(atoi(arg)));
        event("tone %u", unsigned(toneHz.load()));
    } else if (!strcmp(line, "status")) {
        setState(state);
        event("bt %s", btOk ? "ok" : "failed");
        event("buffer %u/%u, underruns %u", unsigned(ringUsed()), unsigned(RING), unsigned(underruns));
    } else if (!strcmp(line, "help")) {
        Serial.println("scan | connect [aa:bb:cc:dd:ee:ff] | disconnect | forget | tone [hz|off] | status");
    } else if (*line) {
        event("error unknown command %s", line);
    }
}

// --- розбір кадрів від S3
struct Parser {
    enum { S0, S1, TYPE, L0, L1, DATA, SUM } st = S0;
    uint8_t type = 0;
    uint16_t len = 0, pos = 0;
    uint8_t sum = 0;
    uint8_t buf[4100];

    void feed(uint8_t b) {
        switch (st) {
            case S0:
                st = b == 0xA5 ? S1 : S0;
                break;
            case S1:
                st = b == 0x5A ? TYPE : (b == 0xA5 ? S1 : S0);
                break;
            case TYPE:
                type = b;
                st = L0;
                break;
            case L0:
                len = b;
                st = L1;
                break;
            case L1:
                len |= uint16_t(b) << 8;
                pos = 0;
                sum = 0;
                st = len > sizeof(buf) ? S0 : (len ? DATA : SUM);
                break;
            case DATA:
                buf[pos++] = b;
                sum += b;
                if (pos == len)
                    st = SUM;
                break;
            case SUM:
                st = S0;
                if (b == sum)
                    handle();
                break;
        }
    }

    void handle() {
        if (type == 'P') {
            const uint32_t g = granted.load();
            granted = g > len ? g - len : 0;
            if (state == State::Streaming)
                ringPut(buf, len);
        } else if (type == 'C') {
            buf[len < sizeof(buf) ? len : sizeof(buf) - 1] = 0;
            command(reinterpret_cast<char*>(buf));
        }
    }
} parser;

char consoleLine[96];
size_t consoleLen = 0;

} // namespace

// Arduino (ядро 4.x) інакше звільняє пам'ять Bluetooth Classic на старті — і контролер не запуститься
extern "C" bool btClassicInUse() {
    return true;
}

void setup() {
    pinMode(DAC_XSMT, OUTPUT);
    digitalWrite(DAC_XSMT, HIGH);
    Serial.begin(115200);
    linkMtx = xSemaphoreCreateMutex();
    Serial1.setRxBufferSize(16 * 1024);
    Serial1.begin(LINK_BAUD, SERIAL_8N1, LINK_RX, LINK_TX);
    prefs.begin("btbridge");
    hasPeer = prefs.getBytes("peer", peer, sizeof(peer)) == sizeof(peer);
    autoOn = prefs.getBool("auto", true);
    btBegin();
    Serial.println("[btbridge] ready, type help");
    event("ready");
    lastAttempt = millis() - RECONNECT_MS + 1500; // автопідключення невдовзі після старту
}

void loop() {
    // PCM і команди від S3
    uint8_t chunk[512];
    int n;
    while ((n = Serial1.read(chunk, sizeof(chunk))) > 0)
        for (int i = 0; i < n; i++)
            parser.feed(chunk[i]);

    // консоль
    while (Serial.available()) {
        const char c = char(Serial.read());
        static int esc = 0; // пропуск ESC-послідовностей (стрілки)
        if (esc) {
            if (esc == 1 && c == '[') {
                esc = 2;
            } else if (esc == 2 && ((c >= '0' && c <= '9') || c == ';')) {
            } else {
                esc = 0;
            }
            continue;
        }
        if (c == 27) {
            esc = 1;
        } else if (c == 8 || c == 127) {
            if (consoleLen)
                consoleLen--;
        } else if (c == '\r' || c == '\n') {
            consoleLine[consoleLen] = 0;
            if (consoleLen)
                command(consoleLine);
            consoleLen = 0;
        } else if (c >= ' ' && consoleLen < sizeof(consoleLine) - 1) {
            consoleLine[consoleLen++] = c;
        }
    }

    // кредити: поки йде звук на колонку, дозволяємо S3 заповнити вільне місце
    if (state == State::Streaming) {
        const uint32_t used = ringUsed() + granted.load();
        if (used + 4096 <= TARGET) {
            const uint32_t g = (TARGET - used) & ~3u;
            granted += g;
            sendFrame('G', &g, 4);
        }
    }

    // автопідключення до відомої колонки
    if (state == State::Idle && hasPeer && autoOn && !scanning && int32_t(millis() - lastAttempt) > int32_t(RECONNECT_MS))
        connectPeer();

    delay(2);
}
