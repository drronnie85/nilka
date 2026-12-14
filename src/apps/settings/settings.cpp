#include "settings.h"

#include "apps/about/about.h"
#include "apps/btspeaker/btspeaker.h"
#include "apps/filemanager/filemanager.h"
#include "apps/launcher/launcher.h"
#include "apps/login/login.h"
#include "system/dialogs/auth.h"
#include "apps/textviewer/textviewer.h"
#include "apps/usbdrive/usbdriveapp.h"
#include "system/feedback.h"
#include "apps/soundconfig/soundconfig.h"
#include "apps/statusbarconfig/statusbarconfig.h"
#include "apps/serverconfig/serverconfig.h"
#include "apps/wificonfig/wificonfig.h"
#include "system/appmanager.h"
#include "system/i18n.h"
#include "system/menuapp.h"
#include "system/ui.h"
#include "system/screen.h"
#include "apps/services/services.h"
#include "apps/packages/packages.h"
#include "apps/extconfig/extconfig.h"
#include "apps/wallpaperconfig/wallpaperconfig.h"
#include "system/dialogs/filepicker.h"
#include "system/factoryreset.h"
#include "system/notify.h"
#include "system/users.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/textinput.h"
#include "system/dialogs/numberinput.h"
#include "services/network/network.h"

#include <ctype.h>
#include <stdio.h>

#include <string>

#include <nilka.h>

namespace {
namespace fs = nilka::fs;

// Значення праворуч у пунктах-розділах (як в Android: «Мережа — назва мережі»)
std::string networkValue() {
    if (!network::enabled())
        return ui::tr("off");
    if (ui::screen().round) // назва мережі поруч з «Мережа» на круглому не влазить
        return "";
    return nilka::wifi::state() == nilka::wifi::State::Connected ? nilka::wifi::ssid() : std::string();
}

std::string storageValue() { // вільне місце на SD (без картки — на flash); короткий — влазить на круглому
    const char* vol = fs::mounted(fs::SD) ? fs::SD : fs::FLASH;
    fs::Info inf;
    if (!fs::info(vol, inf))
        return "";
    return fs::formatSize(inf.total - inf.used); // вільно
}

std::string withValue(const char* name, const std::string& value) {
    return value.empty() ? std::string(ui::tr(name)) : std::string(ui::tr(name)) + "\t" + value;
}

ui::App* makeRemoteMenu() {
    auto* app = new ui::MenuApp(ui::tr("Servers"));
    app->add(LV_SYMBOL_KEYBOARD, "Telnet", ui::MenuApp::opener(ServerConfigApp::forTelnet));
    app->add(LV_SYMBOL_DRIVE, "FTP", ui::MenuApp::opener(ServerConfigApp::forFtp));
    app->add(LV_SYMBOL_UPLOAD, "Web (OTA)", ui::MenuApp::opener(ServerConfigApp::forWeb));
    return app;
}

ui::App* makeNetworkMenu() {
    auto* app = new ui::MenuApp(ui::tr("Network"));
    app->add(LV_SYMBOL_WIFI, "WiFi", ui::MenuApp::opener<WiFiConfigApp>());
    app->add(LV_SYMBOL_UPLOAD, ui::tr("Servers"), ui::MenuApp::opener(makeRemoteMenu));
    return app;
}

// Пристрої: колонка (якщо є міст), модуль розширення, SD як USB-флешка
ui::App* makeDevicesMenu() {
    auto* app = new ui::MenuApp(ui::tr("Devices"));
    if (nilka::btaudio::available())
        app->add(LV_SYMBOL_BLUETOOTH, "Bluetooth", ui::MenuApp::opener<BtSpeakerApp>());
    app->add(LV_SYMBOL_SHUFFLE, ui::tr("Extension"), ui::MenuApp::opener<ExtConfigApp>());
    if (nilka::usbdrive::available())
        app->add(LV_SYMBOL_USB, ui::tr("USB drive"), ui::MenuApp::opener<UsbDriveApp>());
    return app;
}

ui::App* makeAppsMenu() {
    auto* app = new ui::MenuApp(ui::tr("Apps"));
    app->add(LV_SYMBOL_DRIVE, ui::tr("Packages"), ui::MenuApp::opener<PackagesApp>());
    app->add(LV_SYMBOL_PLAY, ui::tr("Services"), ui::MenuApp::opener<ServicesApp>());
    return app;
}

// Сховище: томи (місце, USB, форматування) і домашня папка
ui::App* makeStorageMenu() {
    auto* app = new ui::MenuApp(ui::tr("Storage"));
    for (const char* vol : {fs::SD, fs::FLASH}) {
        fs::Info inf;
        std::string v;
        if (fs::info(vol, inf))
            v = fs::formatSize(inf.total - inf.used); // вільно; обсяг і зайняте — у властивостях тому
        else
            v = "\xE2\x80\x94"; // — не змонтовано
        const std::string path = vol;
        app->add(LV_SYMBOL_DRIVE, std::string(vol == fs::SD ? "SD" : "Flash") + "\t" + v, [path] {
            FileManagerApp::openVolume(path);
        });
    }
    // Домашня папка (/home): вибір папки на /sd чи /flash; вміст не переноситься
    auto homeLabel = [] {
        return std::string(ui::tr("Folder")) + "\t" + fs::home();
    };
    const int homeItem = app->count();
    app->add(LV_SYMBOL_HOME, homeLabel(), [app, homeLabel, homeItem] {
        ui::pickFolder(ui::tr("Home folder"), fs::home(), [app, homeLabel, homeItem](const std::string& p) {
            if (!fs::setHome(p))
                ui::notify(ui::tr("Only on /sd or /flash"));
            app->setText(homeItem, homeLabel());
        });
    });
    return app;
}

// ---------------------------------------------------------------- дата й час
std::string zoneName() {
    const std::string tz = nilka::timesync::timezone();
    const char* n = nilka::timesync::zoneName(tz);
    return n ? ui::tr(n) : tz;
}

std::string timeValue(const char* fmt) { // "%H:%M" або "%d.%m.%Y"; час ще невідомий — «невідомо»
    struct tm t;
    if (!nilka::timesync::local(t))
        return ui::tr("unknown");
    char buf[32];
    strftime(buf, sizeof(buf), fmt, &t);
    return buf;
}

ui::App* makeZoneMenu(std::function<void()> changed) {
    auto* app = new ui::MenuApp(ui::tr("Time zone"));
    const std::string cur = nilka::timesync::timezone();
    size_t n;
    const nilka::timesync::Zone* zs = nilka::timesync::zones(n);
    for (size_t k = 0; k < n; k++) {
        const nilka::timesync::Zone& z = zs[k];
        const std::string tz = z.tz;
        app->add(tz == cur ? LV_SYMBOL_OK : nullptr, ui::tr(z.name), [app, tz, changed] {
            nilka::timesync::setTimezone(tz);
            if (changed)
                changed();
            ui::post([app] {
                app->close();
            });
        });
    }
    return app;
}

ui::App* makeDateTimeMenu() {
    auto* app = new ui::MenuApp(ui::tr("Date & time"));
    const int timeItem = app->count();
    app->add(LV_SYMBOL_BELL, withValue("Time", timeValue("%H:%M")));
    app->add(LV_SYMBOL_LIST, withValue("Date", timeValue("%d.%m.%Y")));
    const int zoneItem = app->count();
    auto changed = [app, timeItem, zoneItem] {
        app->setText(timeItem, withValue("Time", timeValue("%H:%M")));
        app->setText(timeItem + 1, withValue("Date", timeValue("%d.%m.%Y")));
        app->setText(zoneItem, withValue("Zone", zoneName()));
    };
    app->add(LV_SYMBOL_GPS, withValue("Zone", zoneName()), [changed] {
        ui::AppManager::open(makeZoneMenu(changed));
    });
    // Синхронізувати зараз (SNTP): у фоні — до 5 с; результат — повідомленням
    app->add(LV_SYMBOL_REFRESH, ui::tr("Sync"), [] {
        if (nilka::wifi::state() != nilka::wifi::State::Connected) {
            ui::notify(ui::tr("No network"));
            return;
        }
        ui::notify(ui::tr("Syncing…"), 1500);
        nilka::os::startTask("ntp", [](void*) {
            double off = 0;
            char buf[64];
            if (nilka::timesync::syncNow("pool.ntp.org", 5000, &off))
                snprintf(buf, sizeof(buf), ui::tr("Time synced (%+.1f s)"), off);
            else
                snprintf(buf, sizeof(buf), "%s", ui::tr("Sync failed"));
            ui::notify(buf, 2500);
        }, nullptr, 6 * 1024, 1, -1);
    });
    return app;
}

// ---------------------------------------------------------------- ім'я пристрою, журнал
std::string deviceNameLabel() {
    return std::string(ui::tr("Name")) + "\t" + nilka::wifi::hostname();
}

// <ім'я>.local у мережі й запрошення оболонки; на кожному пристрої своє (за замовчуванням — з MAC)
void editDeviceName(std::function<void()> done) {
    ui::AppManager::open(new ui::TextInput(ui::tr("Device name"), nilka::wifi::hostname(), false, [done](const std::string& v) {
        std::string h;
        for (char c : v) {
            c = char(tolower(uint8_t(c)));
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')
                h += c;
        }
        if (h.size() > 31)
            h.resize(31);
        network::setHostname(h == nilka::wifi::defaultHostname() ? "" : h);
        if (done)
            done();
    }));
}

// Журнал (dmesg): знімок кільця в /tmp і перегляд; звіт про збій — /var/log/crash.log (пише syslogd)
void openSystemLog() {
    const std::string path = std::string(fs::TMP) + "/dmesg.txt";
    const std::string text = nilka::syslog::read();
    FILE* f = fs::open(path, "wb");
    if (!f) {
        ui::notify(ui::tr("Can't open"));
        return;
    }
    fwrite(text.data(), 1, text.size(), f);
    fs::close(f);
    ui::AppManager::open(new TextViewerApp(path));
}

constexpr const char* CRASH_LOG = "/var/log/crash.log";

ui::App* makeDisplayMenu() {
    auto* app = new ui::MenuApp(ui::tr("Display"));
    if (ui::brightnessSupported()) {
        auto bright = [] { return std::string(ui::tr("Brightness")) + "\t" + std::to_string(ui::brightness()) + "%"; };
        const int brightItem = app->count();
        app->add(LV_SYMBOL_EYE_OPEN, bright(), [app, bright, brightItem] {
            ui::NumberSpec s;
            s.value = ui::brightness();
            s.min = 5;
            s.max = 100;
            s.step = 5;
            s.hasMin = s.hasMax = true;
            s.unit = "%";
            s.onChange = [](double v) { ui::setBrightness(int(v), false); };
            ui::pickNumber(ui::tr("Brightness"), s, [app, bright, brightItem](double v) {
                ui::setBrightness(int(v));
                app->setText(brightItem, bright());
            });
        });
    }
    // Поворот: тап — наступні 90°
    auto label = [] {
        return std::string(ui::tr("Rotation")) + "\t" + std::to_string(ui::rotation() * 90) + "\xC2\xB0";
    };
    const int rotItem = app->count();
    app->add(LV_SYMBOL_REFRESH, label(), [app, label, rotItem] {
        ui::setRotation((ui::rotation() + 1) % 4);
        app->setText(rotItem, label());
    });
    app->add(LV_SYMBOL_IMAGE, ui::tr("Wallpaper"), ui::MenuApp::opener<WallpaperConfigApp>());
    app->add(LV_SYMBOL_LIST, ui::tr("Status bar"), ui::MenuApp::opener<StatusBarConfigApp>());
    return app;
}
ui::App* makeLanguageMenu();
ui::App* makeSystemMenu();

// Скидання (як `reset [--keep-wifi]`): зберегти WiFi або скинути все -> підтвердження -> перезавантаження
ui::App* makeResetMenu() {
    auto* app = new ui::MenuApp(ui::tr("Factory reset"));
    for (bool keep : {true, false})
        app->add(keep ? LV_SYMBOL_WIFI : LV_SYMBOL_TRASH, ui::tr(keep ? "Keep WiFi" : "Reset all"), [keep] {
            ui::ask(ui::tr("Reset settings and reboot?"), ui::tr("Installed apps and their data will be removed"), [keep](bool yes) {
                if (!yes)
                    return;
                if (!sys::factoryReset(keep)) // скрипт сам перезавантажить
                    ui::notify(ui::tr("Busy"));
            }, false);
        });
    return app;
}

// Мова: вибір перебудовує всі екрани новою мовою (лаунчер -> Settings -> System -> Language)
void chooseLanguage(ui::Lang l) {
    if (l == ui::language())
        return;
    ui::setLanguage(l);
    ui::post([] {
        ui::AppManager::rebuild({new LauncherApp(), makeSettingsApp(), makeSystemMenu(), makeLanguageMenu()});
    });
}

// ---------------------------------------------------------------- користувачі (інтерфейс — від імені root)
ui::App* makeUsersMenu();

// Список змінився — закрити старий (і сторінку користувача) й відкрити новий
void reopenUsers(ui::App* list, ui::App* page = nullptr) {
    ui::post([list, page] {
        if (page)
            page->close();
        list->close();
        ui::AppManager::open(makeUsersMenu());
    });
}

void askPassword(const std::string& name, std::function<void()> done = nullptr) {
    ui::AppManager::open(new ui::TextInput(name + ": " + ui::tr("Password"), "", true, [name, done](const std::string& p) {
        std::string err;
        if (p.empty())
            return;
        if (users::setPassword(name, p, &err))
            ui::notify(ui::tr("Password changed"));
        else
            ui::notify(err);
        if (done)
            done();
    }));
}

ui::App* makeUserMenu(const std::string& name, ui::App* list) {
    auto* app = new ui::MenuApp(name);
    users::User u;
    users::find(name, u);
    std::string groups;
    for (const std::string& g : users::groupsOf(name))
        groups += (groups.empty() ? "" : ", ") + g;
    app->add(LV_SYMBOL_LIST, std::string(ui::tr("Groups")) + "\t" + groups);
    app->add(LV_SYMBOL_HOME, std::string(ui::tr("Folder")) + "\t" + u.home);
    app->add(LV_SYMBOL_EYE_CLOSE, ui::tr("Password"), [name] {
        askPassword(name);
    });
    const int iconItem = app->count();
    app->add(login::iconOf(name).c_str(), ui::tr("Icon"), [app, name, iconItem] {
        ui::AppManager::open(login::makeIconPicker(name, [app, name, iconItem] {
            app->setIcon(iconItem, login::iconOf(name));
        }));
    });
    auto activeLabel = [name] {
        return ui::trPair("Active", users::enabled(name) ? "on" : "off");
    };
    const int activeItem = app->count();
    app->add(LV_SYMBOL_POWER, activeLabel(), [app, name, activeLabel, activeItem] {
        std::string err;
        if (!users::setEnabled(name, !users::enabled(name), &err))
            ui::notify(err);
        app->setText(activeItem, activeLabel());
    });
    if (name != "root") {
        auto sudoLabel = [name] {
            return ui::trPair("sudo", users::inGroup(name, "sudo") ? "on" : "off");
        };
        const int sudoItem = app->count();
        app->add(LV_SYMBOL_SETTINGS, sudoLabel(), [app, name, sudoLabel, sudoItem] {
            std::string err;
            const bool ok = users::inGroup(name, "sudo") ? users::removeFromGroup(name, "sudo", &err)
                                                         : users::addToGroup(name, "sudo", &err);
            if (!ok)
                ui::notify(err);
            app->setText(sudoItem, sudoLabel());
        });
        app->add(LV_SYMBOL_TRASH, ui::tr("Delete"), [app, name, list] {
            ui::ask(ui::tr("Remove user?"), name, [app, name, list](bool yes) {
                if (!yes)
                    return;
                std::string err;
                if (!users::remove(name, &err))
                    return ui::notify(err);
                reopenUsers(list, app);
            }, false);
        });
    }
    return app;
}

// Автовхід: хто входить сам при старті ("" — екран входу)
std::string autoLoginLabel() {
    const std::string a = users::autoLogin();
    return ui::trPair("Auto login", a.empty() ? ui::tr("off") : a.c_str());
}

ui::App* makeAutoLoginMenu(std::function<void()> changed) {
    auto* app = new ui::MenuApp(ui::tr("Auto login"));
    const std::string cur = users::autoLogin();
    auto choose = [app, changed](const std::string& n) {
        users::setAutoLogin(n);
        changed();
        ui::post([app] { app->close(); });
    };
    app->add(cur.empty() ? LV_SYMBOL_OK : LV_SYMBOL_EYE_CLOSE, ui::tr("Off"), [choose] { choose(""); });
    for (const users::User& u : users::list())
        if (users::enabled(u.name)) {
            const std::string n = u.name;
            app->add(n == cur ? LV_SYMBOL_OK : login::iconOf(n).c_str(), n, [choose, n] { choose(n); });
        }
    return app;
}

// Користувачі. «Вийти» і свій пароль — будь-кому; решта (автовхід, інші користувачі, додати) — адміністратору
// (без sudo — пароль адміністратора, ui::requireAdmin)
ui::App* makeUsersMenu() {
    auto* app = new ui::MenuApp(ui::tr("Users"));
    const std::string me = users::session();
    app->add(LV_SYMBOL_SHUFFLE, ui::tr("Switch user"), [] { // поверх: передумав / не той пароль — назад
        login::changeUser();
    });
    app->add(LV_SYMBOL_POWER, ui::trPair("Log out", me.c_str()), [] { // завершити сеанс -> вибір користувача
        login::logout();
    });
    if (!users::sessionAdmin()) {
        app->add(LV_SYMBOL_EYE_CLOSE, ui::tr("Password"), [me] {
            askPassword(me);
        });
        app->add(login::iconOf(me).c_str(), ui::tr("Icon"), [me] {
            ui::AppManager::open(login::makeIconPicker(me, nullptr));
        });
    }
    const int autoItem = app->count();
    app->add(LV_SYMBOL_LOOP, autoLoginLabel(), ui::adminOnly([app, autoItem] {
        ui::AppManager::open(makeAutoLoginMenu([app, autoItem] {
            app->setText(autoItem, autoLoginLabel());
        }));
    }));
    for (const users::User& u : users::list()) {
        const std::string name = u.name;
        app->add(login::iconOf(name).c_str(), name, ui::adminOnly([name, app] {
            ui::AppManager::open(makeUserMenu(name, app));
        }));
    }
    app->add(LV_SYMBOL_PLUS, ui::tr("Add user"), ui::adminOnly([app] {
        ui::AppManager::open(new ui::TextInput(ui::tr("User name"), "", false, [app](const std::string& n) {
            if (n.empty())
                return;
            std::string err;
            if (!users::add(n, &err))
                return ui::notify(err);
            ui::post([n, app] { // пароль одразу (без нього вхід заблоковано)
                askPassword(n, [app] {
                    reopenUsers(app);
                });
            });
        }));
    }));
    return app;
}

ui::App* makeLanguageMenu() {
    auto* app = new ui::MenuApp(ui::tr("Language"));
    for (ui::Lang l : {ui::Lang::En, ui::Lang::Uk})
        app->add(l == ui::language() ? LV_SYMBOL_OK : nullptr, ui::languageName(l), [l] {
            chooseLanguage(l);
        });
    return app;
}

ui::App* makeSystemMenu() {
    auto* app = new ui::MenuApp(ui::tr("System"));
    app->add(LV_SYMBOL_KEYBOARD, std::string(ui::tr("Language")) + "\t" + ui::languageShort(ui::language()),
             ui::MenuApp::opener(makeLanguageMenu));
    app->add(LV_SYMBOL_BELL, ui::tr("Date & time"), ui::adminOnly(ui::MenuApp::opener(makeDateTimeMenu)));
    const int nameItem = app->count();
    app->add(LV_SYMBOL_EDIT, deviceNameLabel(), ui::adminOnly([app, nameItem] {
        editDeviceName([app, nameItem] {
            app->setText(nameItem, deviceNameLabel());
        });
    }));
    app->add(LV_SYMBOL_SD_CARD, withValue("Storage", storageValue()), ui::adminOnly(ui::MenuApp::opener(makeStorageMenu)));
    app->add(LV_SYMBOL_LIST, ui::tr("Log"), openSystemLog);
    fs::Entry e;
    if (fs::stat(CRASH_LOG, e))
        app->add(LV_SYMBOL_WARNING, ui::tr("Crash report"), [] {
            ui::AppManager::open(new TextViewerApp(CRASH_LOG));
        });
    app->add(LV_SYMBOL_TRASH, ui::tr("Factory reset"), ui::adminOnly(ui::MenuApp::opener(makeResetMenu)));
    return app;
}

// Корінь: розділи зі значеннями праворуч; значення оновлюються, коли повертаємось із розділу
class SettingsApp : public ui::MenuApp {
public:
    SettingsApp() : MenuApp(ui::tr("Settings")) {
        net = count();
        add(LV_SYMBOL_WIFI, withValue("Network", networkValue()), ui::adminOnly(opener(makeNetworkMenu)));
        add(LV_SYMBOL_USB, ui::tr("Devices"), ui::adminOnly(opener(makeDevicesMenu)));
        display = count();
        add(LV_SYMBOL_IMAGE, displayLabel(), opener(makeDisplayMenu));
        if (nilka::audio::available() || nilka::vibro::available()) {
            sound = count();
            add(LV_SYMBOL_VOLUME_MAX, soundLabel(), opener<SoundConfigApp>());
        }
        add(LV_SYMBOL_DRIVE, ui::tr("Apps"), ui::adminOnly(opener(makeAppsMenu)));
        add(LV_SYMBOL_EYE_CLOSE, ui::tr("Users"), opener(makeUsersMenu));
        add(LV_SYMBOL_SETTINGS, ui::tr("System"), opener(makeSystemMenu));
        add(LV_SYMBOL_LIST, ui::tr("About"), opener(makeAboutApp));
    }

protected:
    void onShow() override {
        MenuApp::onShow();
        setText(net, withValue("Network", networkValue()));
        setText(display, displayLabel());
        if (sound >= 0)
            setText(sound, soundLabel());
    }

private:
    static std::string displayLabel() {
        return withValue("Display", ui::brightnessSupported() ? std::to_string(ui::brightness()) + "%" : "");
    }
    static std::string soundLabel() {
        return withValue("Sound", nilka::audio::available() ? std::to_string(ui::feedback::volume()) + "%" : "");
    }
    int net = -1, display = -1, sound = -1;
};
} // namespace

ui::App* makeSettingsApp() {
    return new SettingsApp();
}

