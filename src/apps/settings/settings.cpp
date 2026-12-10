#include "settings.h"

#include "apps/soundconfig/soundconfig.h"
#include "apps/statusbarconfig/statusbarconfig.h"
#include "apps/telnetconfig/telnetconfig.h"
#include "apps/wificonfig/wificonfig.h"
#include "system/menuapp.h"
#include "system/ui.h"

#include <string>

#include <nilka.h>

namespace {
ui::App* makeNetworkMenu() {
    auto* app = new ui::MenuApp("Network");
    app->add(LV_SYMBOL_WIFI, "WiFi", ui::MenuApp::opener<WiFiConfigApp>());
    app->add(LV_SYMBOL_KEYBOARD, "Telnet", ui::MenuApp::opener<TelnetConfigApp>());
    return app;
}

ui::App* makeDisplayMenu() {
    auto* app = new ui::MenuApp("Display");
    app->add(LV_SYMBOL_LIST, "Status bar", ui::MenuApp::opener<StatusBarConfigApp>());
    // Поворот: тап — наступні 90°
    auto label = [] {
        return "Rotation\t" + std::to_string(ui::rotation() * 90) + "\xC2\xB0";
    };
    app->add(LV_SYMBOL_REFRESH, label(), [app, label] {
        ui::setRotation((ui::rotation() + 1) % 4);
        app->setText(1, label());
    });
    return app;
}
} // namespace

ui::App* makeSettingsApp() {
    auto* app = new ui::MenuApp("Settings");
    app->add(LV_SYMBOL_WIFI, "Network", ui::MenuApp::opener(makeNetworkMenu));
    app->add(LV_SYMBOL_IMAGE, "Display", ui::MenuApp::opener(makeDisplayMenu));
    if (nilka::audio::available() || nilka::vibro::available())
        app->add(LV_SYMBOL_VOLUME_MAX, "Sound", ui::MenuApp::opener<SoundConfigApp>());
    return app;
}
