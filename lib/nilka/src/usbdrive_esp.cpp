// nilka::usbdrive на ESP32-S3: USBMSC Arduino (TinyUSB) поверх посекторного доступу fs::sd*.
// І nilka::usbkbd (USB-клавіатура) — тут само: TinyUSB кличе лише цей об'єкт (див. usb_stubs_esp.inc)
#ifndef NILKA_SIM
#include "usbdrive.h"
#include "usbkbd.h"
#include "filesystem.h"
#include "os.h"
#include "sysinfo.h"

#include <Arduino.h>
#include <sdkconfig.h>

#if CONFIG_TINYUSB_MSC_ENABLED
#include <USBMSC.h>
#include <atomic>
#include <esp32-hal-tinyusb.h>
#include <esp_mac.h>
#include <esp_system.h>
#include <soc/rtc_cntl_reg.h>
#include <soc/usb_serial_jtag_reg.h>
#include "usb_stubs_esp.inc"
#endif

namespace nilka {

#if CONFIG_TINYUSB_MSC_ENABLED
namespace {
std::atomic<int> usbMode{0}; // 0 — USB-Serial/JTAG (консоль), 1 — флешка, 2 — клавіатура: до перезапуску одне

// Повернути лінії вбудованому USB-Serial/JTAG. Вибір PHY (OTG чи USB-Serial/JTAG) — у RTC-регістрі, програмний
// перезапуск його не скидає: без цього після reboot лінії лишаються на мертвому OTG і COM-порт не з'являється, а Knob
// на батареї й перевставлення кабелю не скидає. Тож — перед кожним esp_restart (обробник вимкнення) і на старті після
// падіння (recover)
void restorePhy(bool live) {
    if (live)
        tud_disconnect();
    delay(20);
    CLEAR_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG, RTC_CNTL_SW_HW_USB_PHY_SEL | RTC_CNTL_SW_USB_PHY_SEL | RTC_CNTL_USB_PAD_ENABLE);
    CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_PHY_SEL | USB_SERIAL_JTAG_USB_PAD_ENABLE);
    // D-/D+ (GPIO19/20) у нуль — ПК бачить від'єднання і потім перелічить пристрій заново
    pinMode(19, OUTPUT_OPEN_DRAIN);
    pinMode(20, OUTPUT_OPEN_DRAIN);
    digitalWrite(19, LOW);
    digitalWrite(20, LOW);
    delay(100);
    SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_USB_PAD_ENABLE);
}

void onShutdown() {
    if (usbMode)
        restorePhy(true);
}

// Перемкнути USB на OTG з тим, що вже ввімкнено (tinyusb_enable_interface). Напряму, без об'єкта USB Arduino: його
// конструктор ще на старті створює таск "arduino_usb_events" (внутрішня RAM)
bool deviceInit() {
    esp_register_shutdown_handler(onShutdown); // будь-який перезапуск (меню, OTA, sys.reboot) повертає COM-порт
    Serial.setTxTimeoutMs(0); // Serial (USB-Serial/JTAG) за мить зникне — не чекати на нього в log()
    static const std::string product = sys::info().board;
    static char serial[13];
    uint8_t mac[6] = {};
    esp_efuse_mac_get_default(mac);
    snprintf(serial, sizeof(serial), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    tinyusb_device_config_t cfg = {};
    cfg.vid = USB_VID;
    cfg.pid = USB_PID;
    cfg.fw_version = 0x0100;
    cfg.usb_version = 0x0200;
    cfg.usb_class = TUSB_CLASS_MISC;
    cfg.usb_subclass = MISC_SUBCLASS_COMMON;
    cfg.usb_protocol = MISC_PROTOCOL_IAD;
    cfg.usb_attributes = TUSB_DESC_CONFIG_ATT_SELF_POWERED | TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP;
    cfg.usb_power_ma = 500;
    cfg.webusb_url = "";
    cfg.manufacturer_name = "nilka";
    cfg.product_name = product.c_str();
    cfg.serial_number = serial;
    return tinyusb_init(&cfg) == ESP_OK; // PHY -> OTG
}

// Повернути лінії вбудованому USB-Serial/JTAG (обробник вимкнення) і перезапуститись
void deviceRelease() {
    sys::reboot();
}
} // namespace
#endif

namespace usbdrive {
void recover() {
#if CONFIG_TINYUSB_MSC_ENABLED
    // Обробник вимкнення при падінні не кличеться: лінії могли лишитись на OTG. Лише після падіння — щоб не зациклитись,
    // якщо біт стоїть з якоїсь іншої причини (після нашого перезапуску причина — SW)
    const esp_reset_reason_t r = esp_reset_reason();
    const bool crash = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT ||
                       r == ESP_RST_BROWNOUT;
    if (!crash || !(READ_PERI_REG(RTC_CNTL_USB_CONF_REG) & RTC_CNTL_SW_HW_USB_PHY_SEL))
        return;
    os::log("[usb] PHY left on OTG after a crash: restoring\n");
    restorePhy(false);
    esp_restart();
#endif
}
} // namespace usbdrive

namespace usbdrive {

#if CONFIG_TINYUSB_MSC_ENABLED

namespace {
USBMSC* msc = nullptr;
std::atomic<State> cur{State::Off};
std::atomic<uint32_t> activity{0};
uint32_t sectorSize = 512;

int32_t onRead(uint32_t lba, uint32_t offset, void* buffer, uint32_t size) {
    // TinyUSB просить цілі сектори (offset 0, буфер MSC — 4 КБ)
    if (offset || size % sectorSize)
        return -1;
    if (!fs::sdRead(buffer, lba, size / sectorSize))
        return -1;
    activity = os::millis();
    if (cur == State::Waiting)
        cur = State::Connected;
    return int32_t(size);
}

int32_t onWrite(uint32_t lba, uint32_t offset, uint8_t* buffer, uint32_t size) {
    if (offset || size % sectorSize)
        return -1;
    if (!fs::sdWrite(buffer, lba, size / sectorSize))
        return -1;
    activity = os::millis();
    cur = State::Connected;
    return int32_t(size);
}

bool onStartStop(uint8_t, bool start, bool loadEject) {
    if (loadEject && !start)
        cur = State::Ejected;
    return true;
}
} // namespace

bool available() {
    return fs::mounted(fs::SD) && usbMode != 2;
}

bool start() {
    if (msc)
        return cur != State::Failed;
    int idle = 0;
    if (!usbMode.compare_exchange_strong(idle, 1))
        return false;
    if (!fs::sdRawOpen()) {
        cur = State::Failed;
        return false;
    }
    sectorSize = fs::sdSectorSize();
    // Serial (USB-Serial/JTAG) за мить зникне — не чекати на нього в log()
    Serial.setTxTimeoutMs(0);
    msc = new USBMSC();
    msc->vendorID("nilka");
    msc->productID("SD card");
    msc->productRevision("1.0");
    msc->onRead(onRead);
    msc->onWrite(onWrite);
    msc->onStartStop(onStartStop);
    msc->mediaPresent(true);
    msc->begin(fs::sdSectors(), uint16_t(sectorSize));
    cur = State::Waiting;
    if (!deviceInit()) {
        cur = State::Failed;
        return false;
    }
    return true;
}

#else

bool available() {
    return false;
}

bool start() {
    return false;
}

#endif

State state() {
#if CONFIG_TINYUSB_MSC_ENABLED
    return cur;
#else
    return State::Off;
#endif
}

uint32_t lastActivity() {
#if CONFIG_TINYUSB_MSC_ENABLED
    return activity;
#else
    return 0;
#endif
}

void stop() {
#if CONFIG_TINYUSB_MSC_ENABLED
    deviceRelease();
#else
    sys::reboot();
#endif
}

} // namespace usbdrive

namespace usbkbd {

#if CONFIG_TINYUSB_MSC_ENABLED
namespace {
// Звіти: 1 — клавіатура (модифікатори, резерв, 6 клавіш; вихід — світлодіоди), 2 — мультимедійні клавіші.
// Той самий опис, що й у BLE (blekbd_esp.cpp). У boot protocol (BIOS) — лише клавіатура, без номера звіту
const uint8_t REPORT_MAP[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
    0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x95, 0x05, 0x75, 0x01, 0x91, 0x02,
    0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
    0x05, 0x07, 0x19, 0x00, 0x29, 0xFF, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x95, 0x06, 0x75, 0x08, 0x81, 0x00,
    0xC0,
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x02,
    0x19, 0x00, 0x2A, 0xFF, 0x03, 0x15, 0x00, 0x26, 0xFF, 0x03, 0x95, 0x01, 0x75, 0x10, 0x81, 0x00,
    0xC0,
};
constexpr uint8_t ID_KEYS = 1, ID_MEDIA = 2;

std::atomic<uint8_t> leds{0};
std::atomic<uint32_t> revision{0};
State last = State::Off;
os::RecursiveMutex sendMtx;
struct SendLock {
    SendLock() {
        sendMtx.lock();
    }
    ~SendLock() {
        sendMtx.unlock();
    }
};

uint16_t loadDescriptor(uint8_t* dst, uint8_t* itf) {
    const uint8_t str = tinyusb_add_string_descriptor("nilka keyboard");
    // Кінцеві точки 1 — зарезервовані (tinyusb_enable_interface2): деякі BIOS чекають клавіатуру саме там
    const uint8_t d[TUD_HID_INOUT_DESC_LEN] = {
        TUD_HID_INOUT_DESCRIPTOR(*itf, str, HID_ITF_PROTOCOL_KEYBOARD, sizeof(REPORT_MAP), 0x01, 0x81, CFG_TUD_ENDPOINT_SIZE, 1)};
    *itf += 1;
    memcpy(dst, d, sizeof(d));
    return sizeof(d);
}

// Дочекатись вільної кінцевої точки й надіслати; комп'ютер спить — розбудити
bool send(uint8_t id, const uint8_t* d, uint16_t n) {
    if (usbMode != 2 || !tud_mounted())
        return false;
    if (tud_suspended()) {
        tud_remote_wakeup();
        return false;
    }
    SendLock g;
    const bool boot = tud_hid_n_get_protocol(0) == HID_PROTOCOL_BOOT;
    if (boot && id != ID_KEYS)
        return true; // у BIOS мультимедійних немає — мовчки
    for (int i = 0; i < 100 && !tud_hid_n_ready(0); i++)
        delay(1);
    if (!tud_hid_n_ready(0) || !tud_hid_n_report(0, boot ? 0 : id, d, n))
        return false;
    for (int i = 0; i < 50 && !tud_hid_n_ready(0); i++) // дочекатись, поки комп'ютер забере
        delay(1);
    return true;
}
} // namespace

bool available() {
    return usbMode != 1;
}

bool start() {
    if (usbMode == 2)
        return true;
    int idle = 0;
    if (!usbMode.compare_exchange_strong(idle, 2))
        return false;
    if (tinyusb_enable_interface2(USB_INTERFACE_HID, TUD_HID_INOUT_DESC_LEN, loadDescriptor, true) != ESP_OK ||
        !deviceInit()) {
        os::log("[usbkbd] can't start\n");
        return false; // режим лишається: OTG міг уже ввімкнутись — назад лише перезапуском
    }
    return true;
}

void stop() {
    deviceRelease();
}

Status status() {
    Status s;
    if (usbMode == 2)
        s.state = !tud_mounted() ? State::Waiting : tud_suspended() ? State::Suspended : State::Ready;
    if (s.state != last) {
        last = s.state;
        revision++;
    }
    s.leds = leds;
    s.revision = revision;
    return s;
}

bool keys(uint8_t mods, const uint8_t* codes, size_t n) {
    uint8_t r[8] = {mods, 0};
    for (size_t i = 0; i < n && i < 6; i++)
        r[2 + i] = codes[i];
    return send(ID_KEYS, r, sizeof(r));
}

bool consumer(uint16_t usage) {
    const uint8_t r[2] = {uint8_t(usage & 0xFF), uint8_t(usage >> 8)};
    return send(ID_MEDIA, r, sizeof(r));
}

#else

bool available() {
    return false;
}
bool start() {
    return false;
}
void stop() {
    sys::reboot();
}
Status status() {
    return {};
}
bool keys(uint8_t, const uint8_t*, size_t) {
    return false;
}
bool consumer(uint16_t) {
    return false;
}

#endif
} // namespace usbkbd
} // namespace nilka

#if CONFIG_TINYUSB_MSC_ENABLED
// Колбеки HID TinyUSB (таск "usbd"); інтерфейс HID у нас один — клавіатура
extern "C" {
uint8_t const* tud_hid_descriptor_report_cb(uint8_t) {
    return nilka::usbkbd::REPORT_MAP;
}

uint16_t tud_hid_get_report_cb(uint8_t, uint8_t, hid_report_type_t, uint8_t*, uint16_t) {
    return 0;
}

// Світлодіоди: SET_REPORT (id 1) або кінцева точка OUT (id 0, тоді номер — перший байт, якщо не boot)
void tud_hid_set_report_cb(uint8_t, uint8_t id, hid_report_type_t type, uint8_t const* buf, uint16_t n) {
    if (type == HID_REPORT_TYPE_FEATURE || type == HID_REPORT_TYPE_INPUT || !n)
        return;
    uint8_t v;
    if (id == nilka::usbkbd::ID_KEYS || n == 1)
        v = buf[0];
    else if (buf[0] == nilka::usbkbd::ID_KEYS && n >= 2)
        v = buf[1];
    else
        return;
    nilka::usbkbd::leds = v & 0x1F;
    nilka::usbkbd::revision++;
}
}
#endif

#endif
