#include "launcher.h"

#include "apps/about/about.h"
#include "apps/desktop/desktop.h"
#include "apps/filemanager/filemanager.h"
#include "apps/settings/settings.h"
#include "system/appmanager.h"
#include "system/i18n.h"
#include "system/wallpaper.h"

namespace {

struct Entry {
    const char* icon;
    const char* name;
    ui::App* (*create)();
};

template <class T>
ui::App* make() {
    return new T();
}

// Застосунки лаунчера (Montserrat — лише латиниця, тож назви поки англійською)
const Entry entries[] = {
    {LV_SYMBOL_HOME, "Desktop", make<DesktopApp>},
    {LV_SYMBOL_DIRECTORY, "Files", make<FileManagerApp>},
    {LV_SYMBOL_SETTINGS, "Settings", makeSettingsApp},
    {LV_SYMBOL_LIST, "About", makeAboutApp},
};

} // namespace

void LauncherApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle("nilka");
    for (const Entry& e : entries) {
        auto create = e.create;
        menu->add(e.icon, ui::tr(e.name), [create] {
            ui::AppManager::open(create());
        });
    }
}
