#include "list.h"

#include <stdio.h>

void ListApp::onCreate() {
    static const char* icons[] = {LV_SYMBOL_AUDIO, LV_SYMBOL_IMAGE, LV_SYMBOL_FILE, LV_SYMBOL_WIFI, LV_SYMBOL_BLUETOOTH, LV_SYMBOL_GPS, LV_SYMBOL_BELL, LV_SYMBOL_HOME};
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle("List");
    menu->setBack([this] {
        close();
    });
    for (int i = 0; i < 20; i++) {
        char text[24];
        snprintf(text, sizeof(text), "Item %d", i + 1);
        menu->add(icons[i % 8], text, [i] {
            nilka::os::log("[list] activate %d\n", i + 1);
        });
    }
}
