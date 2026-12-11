#include "settings.h"

#include "apps/launcher/launcher.h"
#include "apps/soundconfig/soundconfig.h"
#include "apps/statusbarconfig/statusbarconfig.h"
#include "apps/serverconfig/serverconfig.h"
#include "apps/wificonfig/wificonfig.h"
#include "system/appmanager.h"
#include "system/i18n.h"
#include "system/menuapp.h"
#include "system/ui.h"

#include <string>

#include <nilka.h>

namespace {
ui::App* makeNetworkMenu() {
    auto* app = new ui::MenuApp(ui::tr("Network"));
    app->add(LV_SYMBOL_WIFI, "WiFi", ui::MenuApp::opener<WiFiConfigApp>());
    app->add(LV_SYMBOL_KEYBOARD, "Telnet", ui::MenuApp::opener(ServerConfigApp::forTelnet));
    app->add(LV_SYMBOL_DRIVE, "FTP", ui::MenuApp::opener(ServerConfigApp::forFtp));
    return app;
}

ui::App* makeDisplayMenu() {
    auto* app = new ui::MenuApp(ui::tr("Display"));
    app->add(LV_SYMBOL_LIST, ui::tr("Status bar"), ui::MenuApp::opener<StatusBarConfigApp>());
    // Поворот: тап — наступні 90°
    auto label = [] {
        return std::string(ui::tr("Rotation")) + "\t" + std::to_string(ui::rotation() * 90) + "\xC2\xB0";
    };
    app->add(LV_SYMBOL_REFRESH, label(), [app, label] {
        ui::setRotation((ui::rotation() + 1) % 4);
        app->setText(1, label());
    });
    return app;
}
ui::App* makeLanguageMenu();

// Мова: вибір перебудовує всі екрани новою мовою (лаунчер -> Settings -> Language)
void chooseLanguage(ui::Lang l) {
    if (l == ui::language())
        return;
    ui::setLanguage(l);
    ui::post([] {
        ui::AppManager::rebuild({new LauncherApp(), makeSettingsApp(), makeLanguageMenu()});
    });
}

ui::App* makeLanguageMenu() {
    auto* app = new ui::MenuApp(ui::tr("Language"));
    for (ui::Lang l : {ui::Lang::En, ui::Lang::Uk})
        app->add(l == ui::language() ? LV_SYMBOL_OK : nullptr, ui::languageName(l), [l] {
            chooseLanguage(l);
        });
    return app;
}
} // namespace

ui::App* makeSettingsApp() {
    auto* app = new ui::MenuApp(ui::tr("Settings"));
    app->add(LV_SYMBOL_WIFI, ui::tr("Network"), ui::MenuApp::opener(makeNetworkMenu));
    app->add(LV_SYMBOL_IMAGE, ui::tr("Display"), ui::MenuApp::opener(makeDisplayMenu));
    if (nilka::audio::available() || nilka::vibro::available())
        app->add(LV_SYMBOL_VOLUME_MAX, ui::tr("Sound"), ui::MenuApp::opener<SoundConfigApp>());
    app->add(LV_SYMBOL_KEYBOARD, std::string(ui::tr("Language")) + "\t" + ui::languageShort(ui::language()),
             ui::MenuApp::opener(makeLanguageMenu));
    return app;
}
