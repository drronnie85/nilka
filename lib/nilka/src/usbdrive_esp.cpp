// nilka::usbdrive на ESP32-S3: USBMSC Arduino (TinyUSB) поверх посекторного доступу fs::sd*
#ifndef NILKA_SIM
#include "usbdrive.h"
#include "filesystem.h"
#include "os.h"
#include "sysinfo.h"

#include <Arduino.h>
#include <sdkconfig.h>

#if CONFIG_TINYUSB_MSC_ENABLED
#include <USB.h>
#include <USBMSC.h>
#include <atomic>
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
    USB.manufacturerName("nilka");
    USB.productName(sys::info().board);
    cur = State::Waiting;
    USB.begin(); // PHY -> OTG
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
    sys::reboot();
}

} // namespace usbdrive
} // namespace nilka

#endif
