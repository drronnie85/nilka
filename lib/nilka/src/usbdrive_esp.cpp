// nilka::usbdrive на ESP32-S3: USBMSC Arduino (TinyUSB) поверх посекторного доступу fs::sd*
#ifndef NILKA_SIM
#include "usbdrive.h"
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
#include <soc/rtc_cntl_reg.h>
#include <soc/usb_serial_jtag_reg.h>
#include "usb_stubs_esp.inc"
#endif

namespace nilka {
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
    return fs::mounted(fs::SD);
}

bool start() {
    if (msc)
        return cur != State::Failed;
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
    // Напряму, без об'єкта USB Arduino: його конструктор ще на старті створює таск "arduino_usb_events" (внутрішня RAM)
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
    cfg.usb_attributes = TUSB_DESC_CONFIG_ATT_SELF_POWERED;
    cfg.usb_power_ma = 500;
    cfg.webusb_url = "";
    cfg.manufacturer_name = "nilka";
    cfg.product_name = product.c_str();
    cfg.serial_number = serial;
    cur = State::Waiting;
    if (tinyusb_init(&cfg) != ESP_OK) { // PHY -> OTG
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
    if (msc) {
        // Вибір PHY (OTG чи USB-Serial/JTAG) — у RTC-регістрі, програмний перезапуск його не скидає:
        // без цього після reboot лінії лишаються на мертвому OTG і COM-порт не з'являється (лише вимк./увімк.).
        tud_disconnect();
        delay(20);
        CLEAR_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG,
                            RTC_CNTL_SW_HW_USB_PHY_SEL | RTC_CNTL_SW_USB_PHY_SEL | RTC_CNTL_USB_PAD_ENABLE);
        CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_PHY_SEL | USB_SERIAL_JTAG_USB_PAD_ENABLE);
        // D-/D+ (GPIO19/20) у нуль — ПК бачить від'єднання і потім перелічить пристрій заново
        pinMode(19, OUTPUT_OPEN_DRAIN);
        pinMode(20, OUTPUT_OPEN_DRAIN);
        digitalWrite(19, LOW);
        digitalWrite(20, LOW);
        delay(100);
        SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_USB_PAD_ENABLE);
    }
#endif
    sys::reboot();
}

} // namespace usbdrive
} // namespace nilka

#endif
