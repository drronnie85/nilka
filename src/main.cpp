// nilka — точка входу. Поки що: залізо + LVGL + тестовий екран.
#include <nilka.h>

#include "apps/hello.h"
#include "system/ui.h"

namespace {

void startOs() {
    nilka::begin();
    ui::begin();

    ui::Lock l;
    helloCreate();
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

void loop() { vTaskDelay(pdMS_TO_TICKS(1000)); }

#endif
