// nilka — точка входу: залізо + LVGL + AppManager з кореневим застосунком.
#include <nilka.h>

#include "apps/launcher/launcher.h"
#include "apps/settings/settings.h"
#include "services/ftp/ftp.h"
#include "services/web/web.h"
#include "services/cron/cron.h"
#include "system/procfs.h"
#include "services/syslogd/syslogd.h"
#include "system/wallpaper.h"
#include "services/serialconsole/serialconsole.h"
#include "services/network/network.h"
#include "services/telnet/telnet.h"
#include "system/appmanager.h"
#include "system/feedback.h"
#include "system/i18n.h"
#include "system/svc.h"
#include "system/lua/manifest.h"
#include "system/ui.h"
#include "system/romfs.h"
#include "system/splash.h"
#include "system/statusbar.h"

namespace {

// Внутрішня RAM після кожного кроку старту (шукати, хто її з'їдає)
void memStep(const char* step) {
    nilka::os::log("[mem] %-10s RAM %u KB free\n", step, unsigned(nilka::sys::freeHeap() / 1024));
}

void startOs() {
    memStep("boot");
    nilka::begin();
    sys::mountRom(); // /rom — вбудовані Lua-команди й бібліотеки
    memStep("nilka");
    ui::begin();
    {
        ui::Lock l;
        ui::statusbar::setVisible(false);
        ui::splash::show(); // /flash/boot.gif, поки стартують сервіси
    }
    memStep("ui");
    ui::feedback::begin();
    memStep("feedback");
    network::begin();
    memStep("network");
    telnet::begin();
    memStep("telnet");
    ftp::begin();
    web::begin();
    serialconsole::begin();

    luart::migrateAppData(); // /home/state -> /home/appdata (до першого Lua-скрипта: шпалер, автозапуску)
    ui::loadLanguage();
    ui::Lock l;
    ui::AppManager::start(new LauncherApp());
    ui::splash::hide();
    ui::AppManager::setSettings(makeSettingsApp); // жест / кнопка «налаштування» звідусіль
    ui::wallpaper::apply(); // шпалери під усіма звичайними екранами
    memStep("launcher");
    syslogd::begin(); // /var/log; звіт про падіння — після лаунчера (ui::notify)
    svc::begin(); // Lua-сервіси з /etc/services.d (можуть відкрити полотно — лаунчер уже є)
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

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\n[nilka] boot");
    startOs();
}

void loop() {
    vTaskDelete(nullptr); // loopTask не потрібен: звільняє 8 КБ стеку внутрішньої RAM
}

#endif
