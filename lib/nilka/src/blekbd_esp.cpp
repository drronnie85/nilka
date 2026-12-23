// BLE-клавіатура на NimBLE. Власний клієнт HOGP, а не esp_hidh: той на невдалому сполученні чи обриві робить assert.
// Таск "blekbd" веде все по кроках і чекає подій; колбеки NimBLE (таск "nimble_host") лише записують результат і будять.
#ifndef NILKA_SIM
#include "config.h"

#if NILKA_HAS_BLEKBD
#include "ble.h"
#include "blekbd.h"
#include "hidreport.h"
#include "kbd.h"
#include "os.h"
#include "prefs.h"

#include <algorithm>
#include <atomic>
#include <functional>

#include <stdio.h>
#include <string.h>

#include <esp_bt.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <host/ble_hs.h>
#include <host/util/util.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <nvs.h>

extern "C" void ble_store_config_init(void);

// Пули NimBLE (~40 КБ) — у PSRAM: ядро зібране з MEM_ALLOC_MODE_INTERNAL, тож підміняємо виділення лінкером
// (-Wl,--wrap=nimble_mem_*, platformio.ini). Чіпають їх лише таски — не переривання
extern "C" {
void* __wrap_nimble_mem_malloc(size_t n) {
    return heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
void* __wrap_nimble_mem_calloc(size_t n, size_t size) {
    return heap_caps_calloc_prefer(n, size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
void* __wrap_nimble_mem_realloc(void* p, size_t n) {
    return heap_caps_realloc_prefer(p, n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
void __wrap_nimble_mem_free(void* p) {
    heap_caps_free(p);
}

// Питає ядро Arduino на старті (NVS уже працює): false — пам'ять контролера BLE піде в купу, до перезапуску її не повернути
bool bleInUse(void) {
    nvs_handle_t h;
    if (nvs_open("blekbd", NVS_READONLY, &h) != ESP_OK)
        return false;
    char v[8] = "";
    size_t n = sizeof(v);
    const bool on = nvs_get_str(h, "on", v, &n) == ESP_OK && v[0] == '1';
    nvs_close(h);
    return on;
}
}

namespace nilka {
namespace blekbd {
namespace {

constexpr uint16_t HID_SERVICE = 0x1812, BATTERY_SERVICE = 0x180F;
constexpr uint16_t REPORT = 0x2A4D, REPORT_MAP = 0x2A4B, PROTOCOL_MODE = 0x2A4E, BATTERY_LEVEL = 0x2A19;
constexpr uint16_t CCCD = 0x2902, REPORT_REFERENCE = 0x2908;
constexpr uint16_t APPEARANCE_KEYBOARD = 0x03C1;
constexpr uint16_t NONE = BLE_HS_CONN_HANDLE_NONE;
constexpr int SCAN_MS = 8000;
constexpr const char* PAIR_AGAIN = "pair it again";

struct Seen {
    ble_addr_t addr;
    std::string name;
    int rssi;
    bool keyboard;
};

os::RecursiveMutex mtx;
struct Guard {
    Guard() {
        mtx.lock();
    }
    ~Guard() {
        mtx.unlock();
    }
};

bool started = false;
Status st; // під mtx
std::vector<Seen> seen; // під mtx
os::Signal* wake = nullptr;

// Прохання до таску (під mtx)
bool wantScan = false, wantForget = false, wantPair = false;
ble_addr_t pairAddr;
std::string pairName;

// Стан з'єднання — пишуть колбеки
std::atomic<bool> synced{false}, scanning{false}, connecting{false};
std::atomic<uint16_t> conn{NONE};
std::atomic<int> encStatus{-1}; // -1 — ще немає
// Нове сполучення — лише коли про нього просила людина. Інакше чужий пристрій з адресою збереженої клавіатури міг би
// сполучитись замість неї й друкувати: repaired — була така спроба, з'єднання розриваємо
std::atomic<bool> pairing{false}, repaired{false};
std::atomic<bool> live{false}; // перевірено — клавіші приймаємо

// BLE-спостерігач (nilka::ble): реклама всіх навколо, під mtx. Таблиця — у PSRAM, виділяється з першим observe
constexpr int OBS_MAX = 128, AD_MAX = 31;
struct Obs {
    ble_addr_t addr;
    int8_t rssi;
    uint8_t advLen, rspLen;
    uint32_t first, last, count;
    uint8_t adv[AD_MAX], rsp[AD_MAX];
};
Obs* obs = nullptr;
int nObs = 0;
std::atomic<uint32_t> observeUntil{0};
std::atomic<bool> observeOn{false};

bool observeWanted() {
    return observeOn && int32_t(observeUntil.load() - os::millis()) > 0;
}

// Поточна GATT-операція: одна за раз, буфери — тут, а не в кадрі таску (після тайм-ауту колбек ще може прийти)
struct Chr {
    uint16_t uuid, val, def;
    uint8_t props;
    uint16_t end;
};
std::atomic<int> opStatus{-1};
std::vector<std::pair<uint16_t, uint16_t>> services;
std::vector<Chr> chrs;
std::vector<std::pair<uint16_t, uint16_t>> dscs; // uuid, handle
std::vector<uint8_t> value;

struct Report {
    uint16_t handle;
    uint8_t id;
};
std::vector<Report> reports; // під mtx
hid::Keyboard layout; // під mtx
uint16_t batteryHandle = 0;

void change(const std::function<void(Status&)>& fn) {
    Guard g;
    fn(st);
    st.revision++;
}

void setState(State s) {
    Guard g;
    if (st.state == s)
        return;
    st.state = s;
    st.revision++;
}

std::string text(const ble_addr_t& a) {
    char b[24];
    snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X", a.val[5], a.val[4], a.val[3], a.val[2], a.val[1], a.val[0]);
    return b;
}

// --- колбеки NimBLE

// Спостерігач: запам'ятати пакет (новий пристрій — на місце найдавнішого, коли таблиця повна)
void record(const ble_addr_t& addr, int rssi, const uint8_t* data, uint8_t len, bool rsp) {
    Guard g;
    if (!obs)
        return;
    const uint32_t now = os::millis();
    Obs* o = nullptr;
    for (int i = 0; i < nObs && !o; i++)
        if (ble_addr_cmp(&obs[i].addr, &addr) == 0)
            o = &obs[i];
    if (!o) {
        if (nObs < OBS_MAX) {
            o = &obs[nObs++];
        } else {
            o = &obs[0];
            for (int i = 1; i < nObs; i++)
                if (int32_t(obs[i].last - o->last) < 0)
                    o = &obs[i];
        }
        memset(o, 0, sizeof(*o));
        o->addr = addr;
        o->first = now;
    }
    o->rssi = int8_t(rssi);
    o->last = now;
    o->count++;
    const uint8_t n = len > AD_MAX ? AD_MAX : len;
    if (rsp) {
        memcpy(o->rsp, data, n);
        o->rspLen = n;
    } else {
        memcpy(o->adv, data, n);
        o->advLen = n;
    }
}

void onAdvert(const ble_addr_t& addr, int rssi, const uint8_t* data, uint8_t len, bool rsp) {
    record(addr, rssi, data, len, rsp);
    ble_hs_adv_fields f;
    if (ble_hs_adv_parse_fields(&f, data, len) != 0)
        return;
    bool kb = f.appearance_is_present && f.appearance == APPEARANCE_KEYBOARD;
    const bool other = f.appearance_is_present && !kb; // миша, геймпад — теж HID
    for (int i = 0; i < f.num_uuids16; i++)
        kb = kb || (!other && ble_uuid_u16(&f.uuids16[i].u) == HID_SERVICE);
    const std::string name(f.name ? reinterpret_cast<const char*>(f.name) : "", f.name ? f.name_len : 0);
    Guard g;
    auto it = std::find_if(seen.begin(), seen.end(), [&](const Seen& s) { return ble_addr_cmp(&s.addr, &addr) == 0; });
    if (it == seen.end()) {
        if (seen.size() >= 64)
            return;
        seen.push_back({addr, "", 0, false}); // ім'я і рід можуть прийти різними пакетами
        it = seen.end() - 1;
    }
    const bool fresh = (kb && !it->keyboard) || (it->keyboard && !name.empty() && it->name != name);
    it->rssi = rssi;
    it->keyboard = it->keyboard || kb;
    if (!name.empty())
        it->name = name;
    if (fresh)
        st.revision++;
}

int onGap(ble_gap_event* e, void*) {
    switch (e->type) {
        case BLE_GAP_EVENT_DISC:
            onAdvert(e->disc.addr, e->disc.rssi, e->disc.data, e->disc.length_data,
                     e->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP);
            return 0;
#if MYNEWT_VAL(BLE_EXT_ADV) // ядро Arduino — з розширеною рекламою (BLE 5): усе приходить сюди, і звичайна теж
        case BLE_GAP_EVENT_EXT_DISC:
            onAdvert(e->ext_disc.addr, e->ext_disc.rssi, e->ext_disc.data, e->ext_disc.length_data,
                     (e->ext_disc.props & BLE_HCI_ADV_SCAN_RSP_MASK) != 0);
            return 0;
#endif
        case BLE_GAP_EVENT_DISC_COMPLETE: scanning = false; break;
        case BLE_GAP_EVENT_CONNECT:
            if (e->connect.status == 0)
                conn = e->connect.conn_handle;
            connecting = false;
            break;
        case BLE_GAP_EVENT_DISCONNECT:
            os::log("[blekbd] disconnected, reason 0x%x\n", unsigned(e->disconnect.reason));
            conn = NONE;
            break;
        case BLE_GAP_EVENT_ENC_CHANGE: encStatus = e->enc_change.status; break;
        case BLE_GAP_EVENT_REPEAT_PAIRING: { // клавіатура нас забула — сполучитись наново
            if (!pairing) {
                repaired = true;
                return BLE_GAP_REPEAT_PAIRING_IGNORE;
            }
            ble_gap_conn_desc d;
            if (ble_gap_conn_find(e->repeat_pairing.conn_handle, &d) == 0)
                ble_store_util_delete_peer(&d.peer_id_addr);
            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }
        case BLE_GAP_EVENT_PASSKEY_ACTION:
            if (!pairing) {
                repaired = true;
            } else if (e->passkey.params.action == BLE_SM_IOACT_DISP) {
                ble_sm_io io = {};
                io.action = BLE_SM_IOACT_DISP;
                io.passkey = esp_random() % 1000000;
                change([&](Status& s) { s.passkey = int(io.passkey); });
                ble_sm_inject_io(e->passkey.conn_handle, &io);
            }
            return 0;
        case BLE_GAP_EVENT_NOTIFY_RX: {
            uint8_t b[64];
            uint16_t n = 0;
            if (ble_hs_mbuf_to_flat(e->notify_rx.om, b, sizeof(b), &n) != 0 && !n)
                return 0;
            Guard g;
            if (e->notify_rx.attr_handle == batteryHandle && n) {
                st.battery = std::min<int>(b[0], 100);
                st.revision++;
                return 0;
            }
            for (const Report& r : reports)
                if (live && r.handle == e->notify_rx.attr_handle) {
                    uint8_t mods, keys[hid::Keyboard::MAX_KEYS];
                    const size_t k = layout.decode(r.id, b, n, &mods, keys);
                    kbd::report(mods, keys, k);
                }
            return 0;
        }
        default: return 0;
    }
    wake->give();
    return 0;
}

void finish(int status) {
    opStatus = status == BLE_HS_EDONE ? 0 : status;
    wake->give();
}

int onService(uint16_t, const ble_gatt_error* e, const ble_gatt_svc* s, void*) {
    if (e->status == 0)
        services.push_back({s->start_handle, s->end_handle});
    else
        finish(e->status);
    return 0;
}

int onChr(uint16_t, const ble_gatt_error* e, const ble_gatt_chr* c, void*) {
    if (e->status == 0)
        chrs.push_back({ble_uuid_u16(&c->uuid.u), c->val_handle, c->def_handle, c->properties, 0});
    else
        finish(e->status);
    return 0;
}

int onDsc(uint16_t, const ble_gatt_error* e, uint16_t, const ble_gatt_dsc* d, void*) {
    if (e->status == 0)
        dscs.push_back({ble_uuid_u16(&d->uuid.u), d->handle});
    else
        finish(e->status);
    return 0;
}

int onRead(uint16_t, const ble_gatt_error* e, ble_gatt_attr* a, void*) {
    if (e->status == 0 && a) {
        const size_t old = value.size(), n = OS_MBUF_PKTLEN(a->om);
        if (old + n > 4096) {
            finish(BLE_HS_ENOMEM);
            return BLE_HS_ENOMEM;
        }
        value.resize(old + n);
        ble_hs_mbuf_to_flat(a->om, value.data() + old, uint16_t(n), nullptr);
        return 0;
    }
    finish(e->status);
    return 0;
}

int onWrite(uint16_t, const ble_gatt_error* e, ble_gatt_attr*, void*) {
    finish(e->status);
    return 0;
}

// --- таск

// Прохання щодо клавіатури
bool kbdRequest() {
    Guard g;
    return wantScan || wantForget || wantPair;
}

// Покинути поточний крок: прохання щодо клавіатури або спостерігач (перепідключення й пошук клавіатур чекають)
bool interrupted() {
    return kbdRequest() || observeWanted();
}

// Пошук для спостерігача: активний (імена приходять відповіддю на запит), без фільтра повторів (RSSI наживо);
// слухаємо половину часу — решту радіо лишаємо WiFi
bool startObserving() {
    ble_gap_disc_params p = {};
    p.itvl = 160;
    p.window = 80;
    p.passive = 0;
    p.filter_duplicates = 0;
    uint8_t own = 0;
    ble_hs_id_infer_auto(0, &own);
    scanning = true;
    const int rc = ble_gap_disc(own, BLE_HS_FOREVER, &p, onGap, nullptr);
    if (rc != 0) {
        os::log("[ble] observe: %d\n", rc);
        scanning = false;
    }
    return rc == 0;
}

void stopObserving() {
    if (scanning) {
        ble_gap_disc_cancel();
        scanning = false;
    }
}

// --- передавач (детектор спаму перевіряють ним на другому пристрої)
constexpr uint8_t ADV_INST = 0;
std::vector<std::string> spamAds; // під mtx
std::atomic<uint32_t> spamInterval{100};
std::atomic<bool> spamOn{false};
std::atomic<bool> spamming{false}; // doSpam крутиться (слот реклами зайнятий)
std::atomic<bool> hidOn{false}; // HID-пристрій увімкнено: слот реклами — його
bool advConfigured = false;

void randAddr(ble_addr_t* a) {
    a->type = BLE_ADDR_RANDOM;
    for (int i = 0; i < 6; i++)
        a->val[i] = esp_random() & 0xFF;
    a->val[5] = (a->val[5] & 0x3F) | 0xC0; // валідна статична випадкова адреса (старші біти 11)
}

bool advConfigure() {
    ble_gap_ext_adv_params p = {};
    p.legacy_pdu = 1; // неспрямована, несполучна (NONCONN) — як звичайна реклама-маячок
    p.own_addr_type = BLE_OWN_ADDR_RANDOM;
    p.primary_phy = BLE_HCI_LE_PHY_1M;
    p.secondary_phy = BLE_HCI_LE_PHY_1M;
    p.itvl_min = p.itvl_max = 32; // 20 мс
    p.tx_power = 127;
    return ble_gap_ext_adv_configure(ADV_INST, &p, nullptr, onGap, nullptr) == 0;
}

bool advEmit(const std::string& data) {
    if (ble_gap_ext_adv_active(ADV_INST))
        ble_gap_ext_adv_stop(ADV_INST);
    ble_addr_t a;
    randAddr(&a);
    if (ble_gap_ext_adv_set_addr(ADV_INST, &a) != 0)
        return false;
    os_mbuf* m = ble_hs_mbuf_from_flat(data.data(), uint16_t(data.size()));
    if (!m)
        return false;
    if (ble_gap_ext_adv_set_data(ADV_INST, m) != 0) { // поглинає m лише за успіху — інакше звільняємо самі
        os_mbuf_free_chain(m);
        return false;
    }
    return ble_gap_ext_adv_start(ADV_INST, 0, 0) == 0;
}

void doSpam() {
    if (hidOn) {
        spamOn = false;
        return;
    }
    spamming = true;
    if (!advConfigured) {
        ble_gap_ext_adv_remove(ADV_INST); // слот міг лишитися налаштованим під HID
        advConfigured = advConfigure();
    }
    if (!advConfigured) {
        os::log("[ble] adv configure failed\n");
        spamOn = false;
        spamming = false;
        return;
    }
    size_t idx = 0;
    while (spamOn && !hidOn && !kbdRequest()) {
        std::string data;
        {
            Guard g;
            if (!spamAds.empty())
                data = spamAds[idx++ % spamAds.size()];
        }
        if (!data.empty())
            advEmit(data);
        // мінімум 100 мс: чотири HCI-команди на пакет (stop/addr/data/start), швидше — черга команд
        // контролера переповнюється і стек падає (panic)
        wake->wait(std::max<uint32_t>(100, spamInterval));
    }
    if (ble_gap_ext_adv_active(ADV_INST))
        ble_gap_ext_adv_stop(ADV_INST);
    spamming = false;
}

// Чекати, доки done(); false — тайм-аут або (needConn) обрив з'єднання
template <class F>
bool waitFor(F done, uint32_t ms, bool needConn) {
    const uint32_t t0 = os::millis();
    while (!done()) {
        if ((needConn && conn == NONE) || os::millis() - t0 > ms)
            return false;
        wake->wait(100);
    }
    return true;
}

// Запустити GATT-операцію й дочекатись; 0 — успіх
template <class F>
int op(F start) {
    opStatus = -1;
    const int rc = start();
    if (rc != 0)
        return rc;
    if (!waitFor([] { return opStatus != -1; }, 8000, true))
        return BLE_HS_ETIMEOUT;
    return opStatus;
}

int readAttr(uint16_t handle) {
    value.clear();
    return op([&] { return ble_gattc_read_long(conn, handle, 0, onRead, nullptr); });
}

int findService(uint16_t uuid) {
    services.clear();
    ble_uuid16_t u = BLE_UUID16_INIT(uuid);
    return op([&] { return ble_gattc_disc_svc_by_uuid(conn, &u.u, onService, nullptr); });
}

int findChrs(uint16_t from, uint16_t to) {
    chrs.clear();
    const int rc = op([&] { return ble_gattc_disc_all_chrs(conn, from, to, onChr, nullptr); });
    for (size_t i = 0; i < chrs.size(); i++)
        chrs[i].end = i + 1 < chrs.size() ? uint16_t(chrs[i + 1].def - 1) : to;
    return rc;
}

int findDscs(const Chr& c) {
    dscs.clear();
    if (c.end <= c.val)
        return 0;
    return op([&] { return ble_gattc_disc_all_dscs(conn, c.val, c.end, onDsc, nullptr); });
}

uint16_t descriptor(uint16_t uuid) {
    for (const auto& d : dscs)
        if (d.first == uuid)
            return d.second;
    return 0;
}

int subscribe(uint16_t cccd) {
    const uint8_t on[2] = {1, 0};
    return op([&] { return ble_gattc_write_flat(conn, cccd, on, sizeof(on), onWrite, nullptr); });
}

// Після шифрування: опис звітів і підписка на клавіші. nullptr — усе гаразд, інакше — що не так
const char* openKeyboard() {
    if (findService(HID_SERVICE) != 0 || services.empty())
        return conn == NONE ? "connection lost" : "not a keyboard";
    const auto hids = services;
    int keys = 0;
    for (const auto& s : hids) { // кілька сервісів HID — клавіатура з тачпадом; досить першого з клавішами
        if (keys || findChrs(s.first, s.second) != 0)
            break;
        const std::vector<Chr> all = chrs;
        hid::Keyboard kb;
        bool ok = false;
        for (const Chr& c : all)
            if (c.uuid == REPORT_MAP && readAttr(c.val) == 0)
                ok = kb.parse(value.data(), value.size());
        if (!ok)
            continue;
        {
            Guard g;
            layout = kb;
        }
        for (const Chr& c : all) {
            if (c.uuid == PROTOCOL_MODE) { // звичайний (report) режим, не boot
                const uint8_t mode = 1;
                ble_gattc_write_no_rsp_flat(conn, c.val, &mode, 1);
            }
            if (c.uuid != REPORT || !(c.props & BLE_GATT_CHR_PROP_NOTIFY) || findDscs(c) != 0)
                continue;
            const uint16_t ref = descriptor(REPORT_REFERENCE), cccd = descriptor(CCCD);
            uint8_t id = 0;
            if (ref) {
                if (readAttr(ref) != 0 || value.size() < 2 || value[1] != 1) // 1 — Input
                    continue;
                id = value[0];
            }
            if (!cccd || !kb.has(id))
                continue;
            {
                Guard g;
                reports.push_back({c.val, id});
            }
            if (subscribe(cccd) == 0)
                keys++;
        }
    }
    if (conn == NONE)
        return "connection lost";
    if (!keys)
        return "not a keyboard";
    if (findService(BATTERY_SERVICE) == 0 && !services.empty() && findChrs(services[0].first, services[0].second) == 0) {
        const std::vector<Chr> all = chrs;
        for (const Chr& c : all) {
            if (c.uuid != BATTERY_LEVEL)
                continue;
            if (readAttr(c.val) == 0 && !value.empty())
                change([&](Status& s) { s.battery = std::min<int>(value[0], 100); });
            if ((c.props & BLE_GATT_CHR_PROP_NOTIFY) && findDscs(c) == 0 && descriptor(CCCD)) {
                {
                    Guard g;
                    batteryHandle = c.val;
                }
                subscribe(descriptor(CCCD));
            }
            break;
        }
    }
    return conn == NONE ? "connection lost" : nullptr;
}

// Нічого не шукати, не дзвонити, не тримати
void hangUp() {
    if (scanning) {
        ble_gap_disc_cancel();
        scanning = false;
    }
    if (connecting) {
        ble_gap_conn_cancel();
        waitFor([] { return !connecting; }, 2000, false);
        connecting = false;
    }
    const uint16_t c = conn; // могло встигнути з'єднатись
    if (c != NONE) {
        ble_gap_terminate(c, BLE_ERR_REM_USER_CONN_TERM);
        waitFor([] { return conn == NONE; }, 3000, false);
    }
    Guard g;
    reports.clear();
    batteryHandle = 0;
    if (st.battery != -1 || st.passkey != -1)
        st.revision++;
    st.battery = st.passkey = -1;
}

bool dial(const ble_addr_t& a, uint32_t ms) {
    uint8_t own;
    if (ble_hs_id_infer_auto(0, &own) != 0)
        return false;
    ble_gap_conn_params p = {};
    p.scan_itvl = 160; // 100 мс; слухаємо 30 мс з них — решту радіо лишаємо WiFi
    p.scan_window = 48;
    p.itvl_min = 12; // 15..30 мс
    p.itvl_max = 24;
    p.latency = 0;
    p.supervision_timeout = 400; // 4 с
    encStatus = -1;
    repaired = false;
    connecting = true;
    const int rc = ble_gap_connect(own, &a, int32_t(ms), &p, onGap, nullptr);
    if (rc != 0) {
        os::log("[blekbd] connect: %d\n", rc);
        connecting = false;
        return false;
    }
    waitFor([] { return !connecting || interrupted(); }, ms + 2000, false);
    return conn != NONE;
}

// Ключ, з яким клавіатура сполучена; false — немає
bool readKey(const ble_addr_t& a, ble_store_value_sec* v) {
    ble_store_key_sec k = {};
    k.peer_addr = a;
    return ble_store_read_peer_sec(&k, v) == 0 && v->ltk_present;
}

// Після шифрування поза сполученням: той самий ключ, що й був. Новий — хтось сполучився без нашої згоди: повертаємо старий
bool sameKey(const ble_addr_t& a, const ble_store_value_sec& was) {
    ble_gap_conn_desc d;
    ble_store_value_sec now;
    if (readKey(a, &now) && now.key_size == was.key_size && !memcmp(now.ltk, was.ltk, sizeof(was.ltk)))
        return ble_gap_conn_find(conn, &d) == 0 && d.sec_state.encrypted && d.sec_state.bonded;
    os::runInternal([&] { ble_store_write_peer_sec(&was); });
    return false;
}

// З'єднання є: шифрування (pairing — сполучення) і клавіші
const char* handshake(const ble_addr_t& a) {
    ble_store_value_sec key;
    if (!pairing && !readKey(a, &key))
        return PAIR_AGAIN;
    if (ble_gap_security_initiate(conn) != 0)
        return "connection lost";
    if (!waitFor([] { return encStatus != -1 || repaired; }, pairing ? 60000 : 10000, true))
        return conn == NONE ? "connection lost" : "no answer";
    change([](Status& s) { s.passkey = -1; });
    if (repaired)
        return PAIR_AGAIN;
    if (encStatus != 0) {
        os::log("[blekbd] encryption failed: 0x%x\n", unsigned(encStatus.load()));
        return "pairing failed";
    }
    if (!pairing && !sameKey(a, key))
        return PAIR_AGAIN;
    const char* err = openKeyboard();
    // Ще раз: ключі могли прийти вже після першого шифрування
    return repaired || (!err && !pairing && !sameKey(a, key)) ? PAIR_AGAIN : err;
}

bool savedAddr(ble_addr_t* a) {
    const std::string s = prefs::getString("blekbd", "addr");
    unsigned v[6];
    if (sscanf(s.c_str(), "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6)
        return false;
    for (int i = 0; i < 6; i++)
        a->val[5 - i] = uint8_t(v[i]);
    a->type = uint8_t(prefs::getInt("blekbd", "type", 0));
    return true;
}

void dropSaved() {
    ble_addr_t a;
    if (!savedAddr(&a))
        return;
    os::runInternal([&] { ble_gap_unpair(&a); }); // пише NVS, а стек таску — у PSRAM
    prefs::remove("blekbd", "addr");
    prefs::remove("blekbd", "name");
    prefs::remove("blekbd", "type");
}

void doScan() {
    {
        Guard g;
        wantScan = false;
        seen.clear();
    }
    setState(State::Scanning);
    ble_gap_disc_params p = {};
    p.itvl = 160;
    p.window = 80;
    uint8_t own = 0;
    ble_hs_id_infer_auto(0, &own);
    scanning = true;
    const int rc = ble_gap_disc(own, SCAN_MS, &p, onGap, nullptr);
    if (rc != 0) {
        os::log("[blekbd] scan: %d\n", rc);
        scanning = false;
    }
    waitFor([] { return !scanning || interrupted(); }, SCAN_MS + 1000, false);
    hangUp();
    Guard g;
    os::log("[blekbd] scan: %d around, %d keyboards\n", int(seen.size()),
            int(std::count_if(seen.begin(), seen.end(), [](const Seen& s) { return s.keyboard; })));
}

// Тримати з'єднання, поки є; повертається на обрив або прохання
void serve() {
    kbd::attach(true);
    live = true;
    change([](Status& s) {
        s.state = State::Connected;
        s.error.clear();
    });
    os::log("[blekbd] connected\n");
    // Спостерігач не рве з'єднання: пошук іде паралельно (контролер — на 2 дії: пошук + з'єднання)
    for (;;) {
        waitFor([] { return conn == NONE || kbdRequest() || observeWanted() != scanning.load(); }, UINT32_MAX, false);
        if (conn == NONE || kbdRequest())
            break;
        if (observeWanted() && !scanning) {
            if (!startObserving())
                wake->wait(1000); // не вийшло — не крутитися вхолосту
        } else if (!observeWanted() && scanning)
            stopObserving();
    }
    stopObserving();
    live = false;
    kbd::attach(false);
}

void doPair() {
    ble_addr_t a;
    std::string name;
    {
        Guard g;
        wantPair = false;
        a = pairAddr;
        name = pairName;
    }
    dropSaved();
    change([&](Status& s) {
        s.state = State::Connecting;
        s.addr = text(a);
        s.name = name;
        s.error.clear();
    });
    pairing = true;
    const char* err = dial(a, 15000) ? handshake(a) : "no answer";
    pairing = false;
    if (err) {
        os::log("[blekbd] %s: %s\n", text(a).c_str(), err);
        ble_gap_conn_desc d;
        if (conn != NONE && ble_gap_conn_find(conn, &d) == 0)
            os::runInternal([&] { ble_store_util_delete_peer(&d.peer_id_addr); });
        hangUp();
        change([&](Status& s) {
            s.addr.clear();
            s.name.clear();
            s.error = err;
        });
        return;
    }
    ble_gap_conn_desc d; // справжня адреса, а не тимчасова з реклами
    if (ble_gap_conn_find(conn, &d) == 0)
        a = d.peer_id_addr;
    prefs::putString("blekbd", "addr", text(a));
    prefs::putInt("blekbd", "type", a.type);
    prefs::putString("blekbd", "name", name);
    change([&](Status& s) { s.addr = text(a); });
    serve();
    hangUp();
}

void doReconnect(const ble_addr_t& a) {
    setState(State::Waiting);
    if (!dial(a, 30000)) {
        hangUp();
        if (!interrupted())
            wake->wait(500);
        return;
    }
    setState(State::Connecting);
    const char* err = handshake(a);
    if (!err)
        serve();
    else
        os::log("[blekbd] reconnect: %s\n", err);
    hangUp();
    if (err)
        change([&](Status& s) { s.error = err; });
    if (err && !interrupted())
        os::sleepMs(3000);
}

// Слухати, поки просять (і немає прохань щодо клавіатури)
void doObserve() {
    while (observeWanted() && !kbdRequest() && !spamOn) {
        if (!scanning && !startObserving()) {
            wake->wait(1000);
            continue;
        }
        waitFor([] { return !scanning || !observeWanted() || kbdRequest() || spamOn; }, UINT32_MAX, false);
    }
    stopObserving();
}

void task(void*) {
    waitFor([] { return synced.load(); }, 5000, false);
    ble_hs_util_ensure_addr(0);
    for (;;) {
        bool scan, forgetIt, pair;
        {
            Guard g;
            scan = wantScan;
            forgetIt = wantForget;
            pair = wantPair;
            wantForget = false;
        }
        ble_addr_t a;
        if (forgetIt) {
            dropSaved();
            change([](Status& s) {
                s.addr.clear();
                s.name.clear();
                s.error.clear();
            });
        } else if (pair) {
            doPair();
        } else if (scan) {
            doScan();
        } else if (spamOn) {
            doSpam();
        } else if (observeWanted()) {
            doObserve();
        } else if (savedAddr(&a)) {
            doReconnect(a);
        } else {
            setState(State::Idle);
            wake->wait(5000);
        }
    }
}

void hostTask(void*) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

// Те саме, що nimble_port_init, але контролер — лише на одну клавіатуру: типові налаштування (6 з'єднань, кеш реклами
// на 100 пристроїв) беруть зайву внутрішню RAM
esp_err_t startStack() {
    const auto ram = [] { return unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024); };
    const unsigned before = ram();
    esp_bt_controller_config_t c = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    c.ble_max_act = 4; // пошук + з'єднання з клавіатурою + реклама (передавач чи HID) + з'єднання з комп'ютером
    c.normal_adv_size = 20;
    c.ble_adv_dup_filt_max = 10;
    esp_err_t e = esp_bt_controller_init(&c);
    const unsigned controller = ram();
    if (e == ESP_OK)
        e = esp_bt_controller_enable(ESP_BT_MODE_BLE);
    const unsigned radio = ram();
    if (e == ESP_OK)
        e = esp_nimble_init();
    os::log("[blekbd] RAM %u KB: controller -%u, radio -%u, host -%u\n", before, before - controller, controller - radio,
            radio - ram());
    return e;
}

bool request(const char* what, const std::function<bool()>& fn) {
    if (!os::requireRoot(what) || !started)
        return false;
    bool ok;
    {
        Guard g;
        ok = fn();
    }
    wake->give();
    return ok;
}

// --- HID-пристрій (nilka — клавіатура для комп'ютера). Колбеки GATT і GAP — таск "nimble_host"; звіти шле таск
// застосунку (ble_gatts_notify_custom бере замок стеку сам)
namespace hidev {
using ble::hid::State;

// Опис звітів: 1 — клавіатура (модифікатори, резерв, 6 клавіш; вихід — світлодіоди), 2 — мультимедійні клавіші
const uint8_t REPORT_MAP_DATA[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,                          // Generic Desktop, Keyboard, id 1
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, // модифікатори
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,                                      // резерв
    0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x95, 0x05, 0x75, 0x01, 0x91, 0x02, // світлодіоди
    0x95, 0x01, 0x75, 0x03, 0x91, 0x01,                                      // доповнення
    0x05, 0x07, 0x19, 0x00, 0x29, 0xFF, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x95, 0x06, 0x75, 0x08, 0x81, 0x00, // клавіші
    0xC0,
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x02,                          // Consumer Control, id 2
    0x19, 0x00, 0x2A, 0xFF, 0x03, 0x15, 0x00, 0x26, 0xFF, 0x03, 0x95, 0x01, 0x75, 0x10, 0x81, 0x00,
    0xC0,
};
constexpr uint8_t ID_KEYS = 1, ID_MEDIA = 2;

enum Attr : uintptr_t { INFO, MAP, CONTROL, KEYS_IN, KEYS_OUT, MEDIA_IN, PROTOCOL, REF_KEYS_IN, REF_KEYS_OUT, REF_MEDIA_IN, PNP, MAKER };

uint16_t keysHandle = 0, mediaHandle = 0;
std::atomic<uint16_t> conn{NONE};
std::atomic<bool> encrypted{false}, keysSub{false}, mediaSub{false};
uint8_t lastKeys[8] = {}, lastMedia[2] = {}; // під mtx: читання звіту віддає поточний стан
std::string name; // під mtx
ble::hid::Status hst; // під mtx

void change(const std::function<void(ble::hid::Status&)>& fn) {
    Guard g;
    fn(hst);
    hst.revision++;
}

// Стан з атомарних прапорців
void refresh() {
    change([](ble::hid::Status& s) {
        if (!hidOn)
            s.state = State::Off;
        else if (conn == NONE)
            s.state = State::Advertising;
        else
            s.state = encrypted && keysSub ? State::Ready : State::Connected;
    });
}

int append(ble_gatt_access_ctxt* c, const void* d, size_t n) {
    return os_mbuf_append(c->om, d, uint16_t(n)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

int access(uint16_t, uint16_t, ble_gatt_access_ctxt* c, void* arg) {
    static const uint8_t info[] = {0x11, 0x01, 0x00, 0x02}; // HID 1.11, країна 0, «нормально підключається»
    static const uint8_t pnp[] = {0x02, 0xE5, 0x02, 0x01, 0x00, 0x00, 0x01}; // USB VID 0x02E5 (Espressif), PID 1, версія 1.0
    static const uint8_t protocol = 1; // report
    const Attr a = Attr(uintptr_t(arg));
    if (c->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        if (a == KEYS_OUT) {
            uint8_t b[2] = {};
            uint16_t n = 0;
            ble_hs_mbuf_to_flat(c->om, b, sizeof(b), &n);
            if (n)
                change([&](ble::hid::Status& s) { s.leds = b[n - 1] & 0x1F; }); // інколи з id попереду
        }
        return 0; // Control Point (сон/пробудження), Protocol Mode — приймаємо мовчки
    }
    uint8_t ref[2];
    switch (a) {
        case INFO: return append(c, info, sizeof(info));
        case MAP: return append(c, REPORT_MAP_DATA, sizeof(REPORT_MAP_DATA));
        case PROTOCOL: return append(c, &protocol, 1);
        case PNP: return append(c, pnp, sizeof(pnp));
        case MAKER: return append(c, "nilka", 5);
        case KEYS_IN: {
            Guard g;
            return append(c, lastKeys, sizeof(lastKeys));
        }
        case MEDIA_IN: {
            Guard g;
            return append(c, lastMedia, sizeof(lastMedia));
        }
        case KEYS_OUT: {
            Guard g;
            return append(c, &hst.leds, 1);
        }
        case REF_KEYS_IN: ref[0] = ID_KEYS, ref[1] = 1; return append(c, ref, 2); // 1 — Input
        case REF_KEYS_OUT: ref[0] = ID_KEYS, ref[1] = 2; return append(c, ref, 2); // 2 — Output
        case REF_MEDIA_IN: ref[0] = ID_MEDIA, ref[1] = 1; return append(c, ref, 2);
        default: return BLE_ATT_ERR_UNLIKELY;
    }
}

// Таблиці GATT: NimBLE тримає вказівники, тож статичні; заповнюються в registerServices
ble_uuid16_t uHid = BLE_UUID16_INIT(HID_SERVICE), uDis = BLE_UUID16_INIT(0x180A), uInfo = BLE_UUID16_INIT(0x2A4A),
             uMap = BLE_UUID16_INIT(REPORT_MAP), uControl = BLE_UUID16_INIT(0x2A4C), uReport = BLE_UUID16_INIT(REPORT),
             uProtocol = BLE_UUID16_INIT(PROTOCOL_MODE), uRef = BLE_UUID16_INIT(REPORT_REFERENCE),
             uPnp = BLE_UUID16_INIT(0x2A50), uMaker = BLE_UUID16_INIT(0x2A29);
ble_gatt_dsc_def dKeysIn[2], dKeysOut[2], dMediaIn[2];
ble_gatt_chr_def hidChrs[8], disChrs[3];
ble_gatt_svc_def svcs[3];

ble_gatt_dsc_def* refDsc(ble_gatt_dsc_def* d, Attr a) {
    d[0] = {};
    d[0].uuid = &uRef.u;
    d[0].att_flags = BLE_ATT_F_READ;
    d[0].access_cb = access;
    d[0].arg = reinterpret_cast<void*>(uintptr_t(a));
    d[1] = {};
    return d;
}

ble_gatt_chr_def chr(const ble_uuid16_t& u, Attr a, ble_gatt_chr_flags f, ble_gatt_dsc_def* d = nullptr, uint16_t* h = nullptr) {
    ble_gatt_chr_def c = {};
    c.uuid = &u.u;
    c.access_cb = access;
    c.arg = reinterpret_cast<void*>(uintptr_t(a));
    c.descriptors = d;
    c.flags = f;
    c.val_handle = h;
    return c;
}

// До старту хоста (ble_gatts_count_cfg рахує пам'ять, яку той виділить на синхронізації)
bool registerServices() {
    constexpr ble_gatt_chr_flags R = BLE_GATT_CHR_F_READ, RE = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC;
    hidChrs[0] = chr(uInfo, INFO, R);
    hidChrs[1] = chr(uMap, MAP, RE); // читає першим — шифрування, а з ним і сполучення, починається тут
    hidChrs[2] = chr(uControl, CONTROL, BLE_GATT_CHR_F_WRITE_NO_RSP);
    hidChrs[3] = chr(uReport, KEYS_IN, RE | BLE_GATT_CHR_F_NOTIFY, refDsc(dKeysIn, REF_KEYS_IN), &keysHandle);
    hidChrs[4] = chr(uReport, KEYS_OUT,
                     RE | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC,
                     refDsc(dKeysOut, REF_KEYS_OUT));
    hidChrs[5] = chr(uReport, MEDIA_IN, RE | BLE_GATT_CHR_F_NOTIFY, refDsc(dMediaIn, REF_MEDIA_IN), &mediaHandle);
    hidChrs[6] = chr(uProtocol, PROTOCOL, R | BLE_GATT_CHR_F_WRITE_NO_RSP);
    hidChrs[7] = {};
    disChrs[0] = chr(uPnp, PNP, R);
    disChrs[1] = chr(uMaker, MAKER, R);
    disChrs[2] = {};
    svcs[0] = {};
    svcs[0].type = BLE_GATT_SVC_TYPE_PRIMARY;
    svcs[0].uuid = &uHid.u;
    svcs[0].characteristics = hidChrs;
    svcs[1] = {};
    svcs[1].type = BLE_GATT_SVC_TYPE_PRIMARY;
    svcs[1].uuid = &uDis.u;
    svcs[1].characteristics = disChrs;
    svcs[2] = {};
    ble_svc_gap_init();
    ble_svc_gatt_init();
    int rc = ble_gatts_count_cfg(svcs);
    if (rc == 0)
        rc = ble_gatts_add_svcs(svcs);
    if (rc != 0)
        os::log("[blehid] GATT: %d\n", rc);
    ble_svc_gap_device_name_set("nilka");
    ble_svc_gap_device_appearance_set(APPEARANCE_KEYBOARD);
    return rc == 0;
}

int onGap(ble_gap_event* e, void*);

// Сполучна реклама: прапорці, вигляд «клавіатура», сервіс HID, ім'я (повне — ще й у відповіді на запит)
bool advertise() {
    if (ble_gap_ext_adv_active(ADV_INST))
        ble_gap_ext_adv_stop(ADV_INST);
    ble_gap_ext_adv_remove(ADV_INST); // слот міг бути налаштований передавачем
    advConfigured = false;
    uint8_t own = BLE_OWN_ADDR_PUBLIC;
    ble_hs_id_infer_auto(0, &own);
    ble_gap_ext_adv_params p = {};
    p.connectable = 1;
    p.scannable = 1;
    p.legacy_pdu = 1;
    p.own_addr_type = own;
    p.primary_phy = BLE_HCI_LE_PHY_1M;
    p.secondary_phy = BLE_HCI_LE_PHY_1M;
    p.itvl_min = 48; // 30..50 мс
    p.itvl_max = 80;
    p.tx_power = 127;
    int rc = ble_gap_ext_adv_configure(ADV_INST, &p, nullptr, onGap, nullptr);
    std::string n;
    {
        Guard g;
        n = name;
    }
    std::string adv = {2, 0x01, 0x06, 3, 0x19, char(APPEARANCE_KEYBOARD & 0xFF), char(APPEARANCE_KEYBOARD >> 8), 3, 0x03,
                       char(HID_SERVICE & 0xFF), char(HID_SERVICE >> 8)};
    const size_t room = 31 - adv.size() - 2;
    adv += char((n.size() > room ? room : n.size()) + 1);
    adv += char(n.size() > room ? 0x08 : 0x09); // скорочене / повне ім'я
    adv += n.substr(0, room);
    const std::string rsp = std::string(1, char(std::min<size_t>(n.size(), 29) + 1)) + char(0x09) + n.substr(0, 29);
    if (rc == 0) {
        os_mbuf* m = ble_hs_mbuf_from_flat(adv.data(), uint16_t(adv.size()));
        rc = m ? ble_gap_ext_adv_set_data(ADV_INST, m) : BLE_HS_ENOMEM;
        if (rc != 0 && m)
            os_mbuf_free_chain(m);
    }
    if (rc == 0) {
        os_mbuf* m = ble_hs_mbuf_from_flat(rsp.data(), uint16_t(rsp.size()));
        rc = m ? ble_gap_ext_adv_rsp_set_data(ADV_INST, m) : BLE_HS_ENOMEM;
        if (rc != 0 && m)
            os_mbuf_free_chain(m);
    }
    if (rc == 0)
        rc = ble_gap_ext_adv_start(ADV_INST, 0, 0);
    if (rc != 0)
        os::log("[blehid] advertise: %d\n", rc);
    return rc == 0;
}

int onGap(ble_gap_event* e, void*) {
    switch (e->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (e->connect.status != 0) {
                if (hidOn)
                    advertise();
                break;
            }
            conn = e->connect.conn_handle;
            encrypted = keysSub = mediaSub = false;
            {
                ble_gap_conn_desc d;
                std::string peer;
                if (ble_gap_conn_find(conn, &d) == 0)
                    peer = text(d.peer_id_addr);
                change([&](ble::hid::Status& s) { s.peer = peer; });
                os::log("[blehid] connected %s\n", peer.c_str());
            }
            if (!hidOn) { // вимкнули, поки з'єднувались
                ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
                break;
            }
            ble_gap_security_initiate(conn); // сполучений комп'ютер — одразу шифрування; новий — прохання сполучитись
            break;
        case BLE_GAP_EVENT_DISCONNECT:
            os::log("[blehid] disconnected, reason 0x%x\n", unsigned(e->disconnect.reason));
            conn = NONE;
            encrypted = keysSub = mediaSub = false;
            change([](ble::hid::Status& s) {
                s.peer.clear();
                s.passkey = -1;
                s.leds = 0;
            });
            if (hidOn)
                advertise();
            break;
        case BLE_GAP_EVENT_ADV_COMPLETE:
            if (hidOn && conn == NONE && e->adv_complete.reason != 0)
                advertise();
            break;
        case BLE_GAP_EVENT_ENC_CHANGE:
            encrypted = e->enc_change.status == 0;
            change([](ble::hid::Status& s) { s.passkey = -1; });
            if (!encrypted)
                os::log("[blehid] encryption failed: 0x%x\n", unsigned(e->enc_change.status));
            break;
        case BLE_GAP_EVENT_SUBSCRIBE:
            if (e->subscribe.attr_handle == keysHandle)
                keysSub = e->subscribe.cur_notify;
            else if (e->subscribe.attr_handle == mediaHandle)
                mediaSub = e->subscribe.cur_notify;
            break;
        case BLE_GAP_EVENT_PASSKEY_ACTION:
            if (e->passkey.params.action == BLE_SM_IOACT_DISP) {
                ble_sm_io io = {};
                io.action = BLE_SM_IOACT_DISP;
                io.passkey = esp_random() % 1000000;
                change([&](ble::hid::Status& s) { s.passkey = int(io.passkey); });
                ble_sm_inject_io(e->passkey.conn_handle, &io);
            }
            return 0;
        case BLE_GAP_EVENT_REPEAT_PAIRING: { // комп'ютер нас забув — сполучитись наново (поки ввімкнено, можна будь-кому)
            ble_gap_conn_desc d;
            if (ble_gap_conn_find(e->repeat_pairing.conn_handle, &d) == 0)
                ble_store_util_delete_peer(&d.peer_id_addr);
            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }
        default: return 0;
    }
    refresh();
    return 0;
}

// Надіслати звіт; черга контролера повна — почекати
bool notify(uint16_t handle, const std::atomic<bool>& sub, const uint8_t* d, size_t n) {
    for (int tries = 0; tries < 50; tries++) {
        const uint16_t c = conn;
        if (c == NONE || !encrypted || !sub)
            return false;
        os_mbuf* om = ble_hs_mbuf_from_flat(d, uint16_t(n));
        const int rc = om ? ble_gatts_notify_custom(c, handle, om) : BLE_HS_ENOMEM; // om поглинає за будь-якого результату
        if (rc == 0)
            return true;
        if (rc != BLE_HS_ENOMEM && rc != BLE_HS_EBUSY)
            return false;
        os::sleepMs(20);
    }
    return false;
}

} // namespace hidev
} // namespace

bool available() {
    return true;
}

bool setEnabled(bool on) {
    if (!os::requireRoot("blekbd"))
        return false;
    prefs::putInt("blekbd", "on", on ? 1 : 0);
    setState(on == started ? (on ? State::Idle : State::Off) : State::Restart); // передумали до перезапуску — як було
    if (on && started)
        wake->give();
    return true;
}

void begin() {
    if (!enabled())
        return;
    wake = new os::Signal();
    st.addr = prefs::getString("blekbd", "addr");
    st.name = prefs::getString("blekbd", "name");
    esp_err_t e = ESP_FAIL;
    os::runInternal([&] { e = startStack(); });
    if (e != ESP_OK) {
        os::log("[blekbd] can't start: %s\n", esp_err_to_name(e));
        change([](Status& s) { s.error = "can't start"; });
        return;
    }
    ble_hs_cfg.sync_cb = [] {
        synced = true;
        wake->give();
    };
    ble_hs_cfg.reset_cb = [](int reason) { os::log("[blekbd] host reset %d\n", reason); };
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY; // клавіатура, що вміє, попросить код — набирають його на ній
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();
    hidev::registerServices();
    nimble_port_freertos_init(hostTask);
    started = true;
    {
        os::NoAppTag clean; // спільна служба — не від імені застосунку, що перший її торкнувся
        os::startTask("blekbd", task, nullptr, 6 * 1024, 2, 0, true);
    }
}

bool scan() {
    return request("blekbd scan", [] { return wantScan = true; });
}

std::vector<Device> devices() {
    Guard g;
    std::vector<Device> v;
    for (const Seen& s : seen)
        if (s.keyboard)
            v.push_back({text(s.addr), s.name, s.rssi});
    return v;
}

bool connect(const std::string& addr) {
    return request("blekbd connect", [&] {
        for (const Seen& s : seen)
            if (text(s.addr) == addr) {
                pairAddr = s.addr;
                pairName = s.name.empty() ? addr : s.name;
                return wantPair = true;
            }
        return false;
    });
}

bool forget() {
    return request("blekbd forget", [] { return wantForget = true; });
}

Status status() {
    Guard g;
    return st;
}

} // namespace blekbd

namespace ble {
using namespace blekbd;

bool available() {
    return true;
}

bool running() {
    return started && synced;
}

bool observe(uint32_t ms) {
    if (!started)
        return false;
    {
        Guard g;
        if (!obs && ms) {
            obs = static_cast<Obs*>(heap_caps_calloc(OBS_MAX, sizeof(Obs), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (!obs)
                return false;
        }
    }
    observeUntil = os::millis() + ms;
    observeOn = ms != 0;
    wake->give();
    return true;
}

bool observing() {
    return observeWanted() && scanning;
}

std::vector<Advert> adverts(uint32_t withinMs) {
    std::vector<Advert> out;
    Guard g;
    const uint32_t now = os::millis();
    for (int i = 0; i < nObs; i++) {
        const Obs& o = obs[i];
        if (withinMs && now - o.last > withinMs)
            continue;
        Advert a;
        a.addr = text(o.addr);
        a.random = o.addr.type != BLE_ADDR_PUBLIC;
        a.rssi = o.rssi;
        a.first = o.first;
        a.last = o.last;
        a.count = o.count;
        a.adv.assign(reinterpret_cast<const char*>(o.adv), o.advLen);
        a.rsp.assign(reinterpret_cast<const char*>(o.rsp), o.rspLen);
        out.push_back(std::move(a));
    }
    return out;
}

void clear() {
    Guard g;
    nObs = 0;
}

bool advertise(const std::vector<std::string>& ads, uint32_t intervalMs) {
    if (!started || (hidOn && !ads.empty())) // слот реклами — у HID-пристрою
        return false;
    {
        Guard g;
        spamAds = ads;
    }
    spamInterval = std::max<uint32_t>(100, intervalMs);
    spamOn = !ads.empty();
    wake->give();
    return true;
}

bool advertising() {
    return spamOn;
}

namespace hid {

bool start(const std::string& n) {
    if (!started || !synced)
        return false;
    {
        Guard g;
        hidev::name = n.empty() ? "nilka" : n.substr(0, 29);
        ble_svc_gap_device_name_set(hidev::name.c_str());
    }
    if (hidOn) { // нове ім'я — у рекламу
        if (hidev::conn == NONE)
            hidev::advertise();
        return true;
    }
    spamOn = false; // слот реклами один
    wake->give();
    waitFor([] { return !spamming; }, 2000, false);
    hidOn = true;
    const bool ok = hidev::conn != NONE || hidev::advertise();
    if (!ok)
        hidOn = false;
    hidev::refresh();
    return ok;
}

void stop() {
    if (!hidOn)
        return;
    hidOn = false;
    if (ble_gap_ext_adv_active(ADV_INST))
        ble_gap_ext_adv_stop(ADV_INST);
    const uint16_t c = hidev::conn;
    if (c != NONE) {
        uint8_t none[8] = {};
        hidev::notify(hidev::keysHandle, hidev::keysSub, none, sizeof(none)); // нічого не лишити затиснутим
        ble_gap_terminate(c, BLE_ERR_REM_USER_CONN_TERM);
        waitFor([] { return hidev::conn == NONE; }, 2000, false);
    }
    hidev::refresh();
}

Status status() {
    Guard g;
    return hidev::hst;
}

bool keys(uint8_t mods, const uint8_t* codes, size_t n) {
    uint8_t r[8] = {mods, 0};
    for (size_t i = 0; i < n && i < 6; i++)
        r[2 + i] = codes[i];
    {
        Guard g;
        memcpy(hidev::lastKeys, r, sizeof(r));
    }
    return hidev::notify(hidev::keysHandle, hidev::keysSub, r, sizeof(r));
}

bool consumer(uint16_t usage) {
    const uint8_t r[2] = {uint8_t(usage & 0xFF), uint8_t(usage >> 8)};
    {
        Guard g;
        memcpy(hidev::lastMedia, r, sizeof(r));
    }
    return hidev::notify(hidev::mediaHandle, hidev::mediaSub, r, sizeof(r));
}

bool forget() {
    if (!started)
        return false;
    ble_addr_t peers[MYNEWT_VAL(BLE_STORE_MAX_BONDS)];
    int n = 0;
    if (ble_store_util_bonded_peers(peers, &n, MYNEWT_VAL(BLE_STORE_MAX_BONDS)) != 0)
        return false;
    ble_addr_t kb;
    const bool haveKb = savedAddr(&kb);
    os::runInternal([&] { // пише NVS, а стек таску застосунку може бути в PSRAM
        for (int i = 0; i < n; i++)
            if (!haveKb || ble_addr_cmp(&peers[i], &kb) != 0)
                ble_gap_unpair(&peers[i]); // і розриває з'єднання з ним
    });
    return true;
}

} // namespace hid
} // namespace ble
} // namespace nilka
#endif
#endif
