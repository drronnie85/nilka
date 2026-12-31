#include "login.h"

#include <algorithm>
#include <string>
#include <vector>

#include "apps/desktop/desktop.h"
#include "system/appmanager.h"
#include "system/dialogs/auth.h"
#include "system/dialogs/filepicker.h"
#include "system/dialogs/textinput.h"
#include "system/feedback.h"
#include "system/i18n.h"
#include "system/keyboard.h"
#include "system/menuapp.h"
#include "system/notify.h"
#include "system/statusbar.h"
#include "system/theme.h"
#include "system/ui.h"
#include "system/users.h"
#include "system/wallpaper.h"

namespace login {
namespace {

ui::App* makeLoginApp();

// Особисте (users::prefInt): мова, статусбар, звук; шпалери — окремо (wallpaper)
void applyPersonal() {
    ui::loadLanguage();
    ui::theme::load();
    ui::statusbar::reload();
    ui::feedback::reload();
    ui::keyboard::reload();
    ui::loadSpinGestures();
}

void switchTo(const std::string& name, bool toDesktop) {
    ui::forgetAdmin();
    users::setSession(name);
    ui::post([toDesktop] {
        applyPersonal();
        ui::AppManager::rebuild({toDesktop ? static_cast<ui::App*>(new DesktopApp()) : makeLoginApp()});
        ui::wallpaper::apply();
    });
}

void enter(const std::string& name) {
    switchTo(name, true);
}

class LoginApp : public ui::MenuApp {
public:
    explicit LoginApp(bool back = false) : MenuApp(ui::tr(back ? "Switch user" : "Log in"), back) {
        std::vector<users::User> all = users::list(); // root — останнім (вибраний перший — звичайний користувач)
        std::stable_partition(all.begin(), all.end(), [](const users::User& u) { return u.uid != users::ROOT_UID; });
        for (const users::User& u : all) {
            if (!users::enabled(u.name))
                continue;
            const std::string name = u.name;
            add(iconOf(name).c_str(), name, [name] {
                ui::AppManager::open(new ui::TextInput(name + ": " + ui::tr("Password"), "", ui::TextInput::Password, [name](const std::string& p) {
                    if (users::check(name, p))
                        enter(name);
                    else
                        ui::notify(ui::tr("Wrong password"));
                }));
            });
        }
    }
};

ui::App* makeLoginApp() {
    return new LoginApp();
}

} // namespace

void start() {
    const std::string a = users::autoLogin();
    if (!a.empty() && users::enabled(a)) {
        users::setSession(a);
        applyPersonal(); // шпалери застосує main після робочий стіла
        ui::AppManager::start(new DesktopApp());
    } else
        ui::AppManager::start(new LoginApp());
}

std::string iconOf(const std::string& name) {
    if (!users::enabled(name))
        return LV_SYMBOL_CLOSE;
    const std::string i = users::icon(name);
    if (!i.empty())
        return i;
    users::User u;
    return users::find(name, u) && u.uid == users::ROOT_UID ? LV_SYMBOL_WARNING : LV_SYMBOL_HOME;
}

std::string sessionTitle() {
    const std::string s = users::session();
    if (s.empty())
        return "nilka";
    const std::string i = iconOf(s);
    return (!i.empty() && i[0] != '/' ? i + " " : std::string()) + s;
}

ui::App* makeIconPicker(const std::string& name, std::function<void()> done) {
    static const char* const SYMBOLS[] = {
        LV_SYMBOL_HOME, LV_SYMBOL_EYE_OPEN, LV_SYMBOL_AUDIO, LV_SYMBOL_IMAGE, LV_SYMBOL_VIDEO, LV_SYMBOL_BELL,
        LV_SYMBOL_CHARGE, LV_SYMBOL_TINT, LV_SYMBOL_GPS, LV_SYMBOL_WIFI, LV_SYMBOL_KEYBOARD, LV_SYMBOL_EDIT,
        LV_SYMBOL_SETTINGS, LV_SYMBOL_PLAY, LV_SYMBOL_SHUFFLE, LV_SYMBOL_WARNING,
    };
    auto* app = new ui::MenuApp(name);
    auto set = [app, name, done](const std::string& v) {
        std::string err;
        if (!users::setIcon(name, v, &err))
            ui::notify(err, 2500, ui::NotifyKind::Error);
        if (done)
            done();
        ui::post([app] { app->close(); });
    };
    const std::string cur = users::icon(name);
    app->add(LV_SYMBOL_IMAGE, ui::tr("From file"), [name, set] {
        ui::pickFile(ui::tr("Icon"), "", {".png", ".bmp", ".jpg", ".jpeg"}, [set](const std::string& p) {
            if (!p.empty())
                set(p);
        }, "icon");
    });
    app->add(cur.empty() ? LV_SYMBOL_OK : nullptr, ui::tr("Default"), [set] { set(""); });
    for (const char* s : SYMBOLS)
        app->add(s, s == cur ? ui::tr("current") : "", [set, s] { set(s); });
    return app;
}

void changeUser() {
    ui::AppManager::open(new LoginApp(true));
}

void logout() {
    switchTo("", false);
}

} // namespace login
