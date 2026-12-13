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
#include "apps/services/services.h"
#include "apps/packages/packages.h"
#include "apps/extconfig/extconfig.h"
#include "apps/wallpaperconfig/wallpaperconfig.h"
#include "system/dialogs/filepicker.h"
#include "system/factoryreset.h"
#include "system/notify.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/textinput.h"
#include "system/dialogs/numberinput.h"
#include "services/network/network.h"

#include <ctype.h>
#include <stdio.h>

#include <string>

#include <nilka.h>

namespace {
ui::App* makeNetworkMenu() {
    auto* app = new ui::MenuApp(ui::tr("Network"));
    app->add(LV_SYMBOL_WIFI, "WiFi", ui::MenuApp::opener<WiFiConfigApp>());
    app->add(LV_SYMBOL_KEYBOARD, "Telnet", ui::MenuApp::opener(ServerConfigApp::forTelnet));
    app->add(LV_SYMBOL_DRIVE, "FTP", ui::MenuApp::opener(ServerConfigApp::forFtp));
    app->add(LV_SYMBOL_UPLOAD, "Web (OTA)", ui::MenuApp::opener(ServerConfigApp::forWeb));
    return app;
}

ui::App* makeDisplayMenu() {
    auto* app = new ui::MenuApp(ui::tr("Display"));
    app->add(LV_SYMBOL_LIST, ui::tr("Status bar"), ui::MenuApp::opener<StatusBarConfigApp>());
    app->add(LV_SYMBOL_IMAGE, ui::tr("Wallpaper"), ui::MenuApp::opener<WallpaperConfigApp>());
    // Поворот: тап — наступні 90°
    auto label = [] {
        return std::string(ui::tr("Rotation")) + "\t" + std::to_string(ui::rotation() * 90) + "\xC2\xB0";
    };
    app->add(LV_SYMBOL_REFRESH, label(), [app, label] {
        ui::setRotation((ui::rotation() + 1) % 4);
        app->setText(2, label());
    });
    if (ui::brightnessSupported()) {
        auto bright = [] { return std::string(ui::tr("Brightness")) + "\t" + std::to_string(ui::brightness()) + "%"; };
        app->add(LV_SYMBOL_EYE_OPEN, bright(), [app, bright] {
            ui::NumberSpec s;
            s.value = ui::brightness();
            s.min = 5;
            s.max = 100;
            s.step = 5;
            s.hasMin = s.hasMax = true;
            s.unit = "%";
            s.onChange = [](double v) { ui::setBrightness(int(v), false); };
            ui::pickNumber(ui::tr("Brightness"), s, [app, bright](double v) {
                ui::setBrightness(int(v));
                app->setText(3, bright());
            });
        });
    }
    return app;
}
ui::App* makeLanguageMenu();

// Скидання: усе або все, крім WiFi -> підтвердження -> перезавантаження
ui::App* makeResetMenu() {
    auto* app = new ui::MenuApp(ui::tr("Factory reset"));
    for (bool keep : {true, false})
        app->add(keep ? LV_SYMBOL_WIFI : LV_SYMBOL_TRASH, ui::tr(keep ? "All but WiFi" : "All"), [keep] {
            ui::ask(ui::tr("Reset settings and reboot?"), ui::tr("Installed apps and their data will be removed"), [keep](bool yes) {
                if (!yes)
                    return;
                if (!sys::factoryReset(keep)) // скрипт сам перезавантажить
                    ui::notify(ui::tr("Busy"));
            }, false);
        });
    return app;
}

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
    app->add(LV_SYMBOL_USB, ui::tr("Extension"), ui::MenuApp::opener<ExtConfigApp>());
    app->add(LV_SYMBOL_PLAY, ui::tr("Services"), ui::MenuApp::opener<ServicesApp>());
    app->add(LV_SYMBOL_DRIVE, ui::tr("Packages"), ui::MenuApp::opener<PackagesApp>());
    // Домашня папка (/home — стан Lua, автозапуск): вибір папки на /sd чи /flash; вміст не переноситься
    auto homeLabel = [] {
        return std::string(ui::tr("Home folder")) + "\t" + nilka::fs::home();
    };
    const int homeItem = app->count();
    app->add(LV_SYMBOL_HOME, homeLabel(), [app, homeLabel, homeItem] {
        ui::pickFolder(ui::tr("Home folder"), nilka::fs::home(), [app, homeLabel, homeItem](const std::string& p) {
            if (!nilka::fs::setHome(p))
                ui::notify(ui::tr("Only on /sd or /flash"));
            app->setText(homeItem, homeLabel());
        });
    });
    app->add(LV_SYMBOL_KEYBOARD, std::string(ui::tr("Language")) + "\t" + ui::languageShort(ui::language()),
             ui::MenuApp::opener(makeLanguageMenu));
    app->add(LV_SYMBOL_WARNING, ui::tr("Factory reset"), ui::MenuApp::opener(makeResetMenu));
    return app;
}
