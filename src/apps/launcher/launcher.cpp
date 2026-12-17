#include "launcher.h"

#include "apps/desktop/desktop.h"
#include "apps/filemanager/filemanager.h"
#include "apps/login/login.h"
#include "apps/terminal/terminalapp.h"
#include "system/appmanager.h"
#include "system/i18n.h"
#include "system/wallpaper.h"

namespace {

struct Entry {
    const char* icon;
    const char* name;
    void (*open)();
};

template <class T>
void make() {
    ui::AppManager::open(new T());
}

void settings() {
    ui::AppManager::openSettings(); // уже відкриті — повернутись до них
}

// Застосунки лаунчера (Montserrat — лише латиниця, тож назви поки англійською)
const Entry entries[] = {
    {LV_SYMBOL_HOME, "Desktop", make<DesktopApp>},
    {LV_SYMBOL_DIRECTORY, "Files", make<FileManagerApp>},
    {LV_SYMBOL_KEYBOARD, "Terminal", make<TerminalApp>},
    {LV_SYMBOL_SETTINGS, "Settings", settings},
};

} // namespace

void LauncherApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(login::sessionTitle().c_str()); // хто на екрані
    for (const Entry& e : entries) {
        auto open = e.open;
        menu->add(e.icon, ui::tr(e.name), [open] {
            open();
        });
    }
}

void LauncherApp::onShow() {
    App::onShow();
    menu->setTitle(login::sessionTitle().c_str());
}
