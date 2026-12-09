#include "launcher.h"

#include "apps/demos/dial/dial.h"
#include "apps/demos/list/list.h"
#include "apps/tests/screeninfo/screeninfo.h"
#include "apps/wificonfig/wificonfig.h"
#include "system/appmanager.h"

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
    {LV_SYMBOL_WIFI, "WiFi", make<WiFiConfigApp>},
    {LV_SYMBOL_REFRESH, "Dial", make<DialApp>},
    {LV_SYMBOL_LIST, "List", make<ListApp>},
    {LV_SYMBOL_SETTINGS, "Screen", make<ScreenInfoApp>},
};

} // namespace

void LauncherApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle("nilka");
    for (const Entry& e : entries) {
        auto create = e.create;
        menu->add(e.icon, e.name, [create] {
            ui::AppManager::open(create());
        });
    }
}
