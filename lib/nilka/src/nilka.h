#pragma once
// nilka SDK — апаратний шар (аналог lilka SDK). Без LVGL.
#include "audio.h"
#include "battery.h"
#include "btaudio.h"
#include "buzzer.h"
#include "config.h"
#include "crypto.h"
#include "display.h"
#include "touch.h"
#include "encoder.h"
#include "ext.h"
#include "filesystem.h"
#include "http.h"
#include "imu.h"
#include "input.h"
#include "ble.h"
#include "blekbd.h"
#include "kbd.h"
#include "keys.h"
#include "mdns_svc.h"
#include "mic.h"
#include "net.h"
#include "oom.h"
#include "os.h"
#include "ota.h"
#include "prefs.h"
#include "sysinfo.h"
#include "syslog.h"
#include "timesync.h"
#include "uart.h"
#include "usbdrive.h"
#include "usbkbd.h"
#include "vibro.h"
#include "wifi_sta.h"

namespace nilka {

extern Display display;
extern Backlight backlight;
extern Touch touch;
extern Encoder encoder;
extern Keys keys;
extern Input input;

// Ініціалізує все залізо. maxTransferBytes — найбільша SPI-транзакція. Апаратна межа GPSPI на ESP32-S3 — 32 КБ
// (лічильник бітів 18-розрядний); більші передачі (кадр у ui::pushFrame) esp_lcd ділить сам, тримаючи CS.
void begin(size_t maxTransferBytes = (NILKA_DISPLAY_WIDTH > NILKA_DISPLAY_HEIGHT ? NILKA_DISPLAY_WIDTH : NILKA_DISPLAY_HEIGHT) * 40 * 2);

} // namespace nilka
