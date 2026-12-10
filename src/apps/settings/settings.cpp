#include "settings.h"

#include "apps/statusbarconfig/statusbarconfig.h"
#include "apps/telnetconfig/telnetconfig.h"
#include "apps/wificonfig/wificonfig.h"
#include "system/menuapp.h"

ui::App* makeSettingsApp() {
    auto* app = new ui::MenuApp("Settings");
    app->add(LV_SYMBOL_WIFI, "WiFi", ui::MenuApp::opener<WiFiConfigApp>());
    app->add(LV_SYMBOL_KEYBOARD, "Telnet", ui::MenuApp::opener<TelnetConfigApp>());
    app->add(LV_SYMBOL_LIST, "Status bar", ui::MenuApp::opener<StatusBarConfigApp>());
    return app;
}
