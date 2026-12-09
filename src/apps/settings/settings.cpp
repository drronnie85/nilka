#include "settings.h"

#include "apps/wificonfig/wificonfig.h"
#include "system/menuapp.h"

ui::App* makeSettingsApp() {
    auto* app = new ui::MenuApp("Settings");
    app->add(LV_SYMBOL_WIFI, "WiFi", ui::MenuApp::opener<WiFiConfigApp>());
    return app;
}
