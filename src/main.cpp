// nilka — точка входу: залізо + LVGL + AppManager з кореневим застосунком.
#include <nilka.h>

#include "apps/launcher/launcher.h"
#include "services/network/network.h"
#include "services/telnet/telnet.h"
#include "system/appmanager.h"
#include "system/feedback.h"
#include "system/ui.h"

namespace {

void startOs() {
    nilka::begin();
    ui::begin();
    ui::feedback::begin();
    network::begin();
    telnet::begin();

    ui::Lock l;
    ui::AppManager::start(new LauncherApp());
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
    vTaskDelay(pdMS_TO_TICKS(1000));
}

#endif
