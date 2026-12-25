// nilka — точка входу: залізо + LVGL + AppManager з кореневим застосунком (без екрана — лише сервіси й оболонка).
#include <nilka.h>

#if NILKA_HAS_DISPLAY
#include "apps/login/login.h"
#include "apps/settings/settings.h"
#include "system/appmanager.h"
#include "system/splash.h"
#include "system/statusbar.h"
#include "system/screensaver.h"
#include "system/wallpaper.h"
#endif
#include "services/ftp/ftp.h"
#include "services/web/web.h"
#include "services/cron/cron.h"
#include "system/procfs.h"
#include "services/syslogd/syslogd.h"
#include "services/serialconsole/serialconsole.h"
#include "services/network/network.h"
#include "services/ssh/ssh.h"
#include "services/telnet/telnet.h"
#include "system/feedback.h"
#include "system/sounds.h"
#include "system/i18n.h"
#include "system/svc.h"
#include "system/users.h"
#include "system/lua/manifest.h"
#include "system/ui.h"
#include "system/romfs.h"

#ifdef NILKA_NO_PSRAM // дослід: плата з PSRAM поводиться, як без неї (ядро Arduino тоді не додає її до купи)
extern "C" bool testSPIRAM(void) {
    return false;
}
#endif

namespace {

// Пам'ять після кожного кроку старту (шукати, хто її з'їдає)
void memStep(const char* step) {
    nilka::os::log("[mem] %-10s RAM %u KB, PSRAM %u KB free\n", step, unsigned(nilka::sys::freeHeap() / 1024), unsigned(nilka::sys::freePsram() / 1024));
}

void startOs() {
    memStep("boot");
    nilka::begin();
    sys::mountRom(); // /rom — вбудовані Lua-команди й бібліотеки
    users::begin(); // права доступу до файлів (не-root — без запису в системні папки)
    memStep("nilka");
#if NILKA_HAS_DISPLAY
    ui::begin();
    {
        ui::Lock l;
        ui::statusbar::setVisible(false);
        ui::splash::show(); // /flash/boot.gif, поки стартують сервіси
    }
    memStep("ui");
#endif
    ui::feedback::begin();
    ui::sounds::begin();
    memStep("feedback");
    network::begin();
    memStep("network");
    nilka::blekbd::begin();
    memStep("blekbd");
    telnet::begin();
    memStep("telnet");
    ssh::begin();
    ftp::begin();
    web::begin();
    serialconsole::begin();

    ui::loadLanguage();
#if NILKA_HAS_DISPLAY
#ifndef NILKA_SIM
    ui::splash::wait(); // у симуляторі вікно оживає лише після startOs — чекати нічого
#endif
    ui::Lock l;
    login::start(); // автовхід (робочий стіл) або екран входу
    ui::splash::hide();
    ui::AppManager::setSettings(launchSettings); // жест / кнопка «налаштування» звідусіль
    ui::wallpaper::apply(); // шпалери під усіма звичайними екранами
    ui::screensaver::begin();
    memStep("desktop");
#endif
    syslogd::begin(); // /var/log; звіт про падіння — після робочого столу (ui::notify)
    svc::begin(); // Lua-сервіси з /etc/services.d (можуть відкрити полотно — робочий стіл уже є)
    procfs::begin(); // /proc
    cron::begin(); // /etc/crontab
#ifndef NILKA_SIM
    // Далі лог — лише в dmesg / /var/log: не змішується з консоллю (USB-COM). `dmesg -E` — повернути
    nilka::os::log("[nilka] started; log continues in dmesg (dmesg -E — also to console)\n");
    nilka::syslog::setConsole(false);
#endif
}

} // namespace

#ifdef NILKA_SIM
// ПК-симулятор: вікно Win32 замість заліза (lib/nilka/src/sim). Вікно має жити в головному потоці.
#include <sim/sim.h>

int main(int argc, char** argv) {
    nilka::sim::init(argc, argv);
    startOs();
    return nilka::sim::run();
}

#else
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>

// startOs (робочий стіл, статусбар зі знімками LVGL) іде в loopTask: 8 КБ за замовчуванням не вистачало — з LVGL на -O2
// переповнення тихо псувало купу (interrupt wdt на замку купи). Таск видаляється в loop(), тож стек — лише на старті.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

void setup() {
    // malloc від 64 Б — спершу в PSRAM (ядро: від 4 КБ, CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL). Внутрішня RAM — для стеків,
    // DMA і найдрібнішого; кому потрібна саме внутрішня (ISR, DMA, стеки FreeRTOS) — просять її явно через heap_caps.
    heap_caps_malloc_extmem_enable(64);
    // Idle-таск ядра 0 під наглядом watchdog (5 с у ядрі Arduino): кілька зайнятих тасків одразу (шпалери, сервіси,
    // встановлення пакета) забирали весь час ядра — і це вважалось зависанням. Справжнє зависання ловимо за 30 с.
    const esp_task_wdt_config_t wdt = {30000, 1, true}; // мс, маска idle-тасків (ядро 0), panic
    esp_task_wdt_reconfigure(&wdt);
    Serial.setRxBufferSize(2048); // типові 256 Б обрізали довгі вставлені команди
    Serial.begin(115200);
    delay(200);
    Serial.println("\n[nilka] boot");
    startOs();
}

void loop() {
    vTaskDelete(nullptr); // loopTask не потрібен: звільняє 8 КБ стеку внутрішньої RAM
}

#endif
