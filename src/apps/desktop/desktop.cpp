#include "desktop.h"

#include <nilka.h>

#include "apps/filemanager/filemanager.h"
#include "apps/luaconfig/luaconfig.h"
#include "system/appmanager.h"
#include "system/dialogs/ask.h"
#include "system/i18n.h"
#include "system/menuapp.h"
#include "system/notify.h"
#include "system/ui.h"

namespace fs = nilka::fs;

const std::string& DesktopApp::dir() {
    static const std::string d = std::string(fs::HOME) + "/desktop";
    return d;
}

void DesktopApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(ui::tr("Desktop"));
    menu->setBack([this] {
        close();
    });
    rebuild();
}

void DesktopApp::onShow() {
    if (shown++) // повернулись (могли додати/прибрати ярлики)
        rebuild();
}

bool DesktopApp::onEvent(const nilka::Event& e) {
    if (e.action == nilka::Action::Menu && menu->selected() >= 0) {
        const int i = menu->selected();
        if (i < int(items.size()) && items[size_t(i)].lua) {
            // Lua: про застосунок (з маніфесту), налаштування, прибрати
            const std::string t = items[size_t(i)].target;
            luart::Manifest m;
            luart::readManifest(t, m);
            auto* app = new ui::MenuApp(m.title());
            ui::MenuApp* a = app;
            for (const auto& r : LuaConfigApp::aboutRows(m))
                app->add(r.first.c_str(), r.second);
            if (!m.config.empty())
                app->add(LV_SYMBOL_SETTINGS, ui::tr("Settings"), [a, t] {
                    ui::post([a, t] {
                        a->close();
                        ui::AppManager::open(new LuaConfigApp(t));
                    });
                });
            if (LuaConfigApp::hasState(t)) {
                const std::string title = m.title();
                app->add(LV_SYMBOL_REFRESH, ui::tr("Reset state"), [a, t, title] {
                    LuaConfigApp::askResetState(t, title, [a](bool yes) {
                        if (yes)
                            a->close();
                    });
                });
            }
            app->add(LV_SYMBOL_TRASH, ui::tr("Remove from desktop"), [this, a, i] {
                ui::post([this, a, i] {
                    a->close();
                    askRemove(i);
                });
            });
            ui::AppManager::open(app);
        } else {
            askRemove(i);
        }
        return true;
    }
    return menu->handle(e);
}

void DesktopApp::rebuild() {
    const int sel = menu->selected();
    menu->clear();
    items.clear();
    if (!fs::mounted(fs::HOME)) {
        menu->add(LV_SYMBOL_WARNING, ui::tr("/home is not mounted"));
        return;
    }
    std::vector<fs::Entry> list;
    fs::list(dir(), list);
    for (const fs::Entry& e : list) {
        Item it{fs::join(dir(), e.name), fs::join(dir(), e.name), e.dir};
        std::string label = e.name;
        if (!e.dir && fs::isLink(it.file)) {
            it.target = fs::readLink(it.file);
            fs::Entry st;
            it.dir = fs::stat(it.target, st) && st.dir;
            label = fs::basename(it.target);
        }
        std::string icon = FileManagerApp::iconOf(it.target, it.dir);
        if (it.dir) {
            label += "/";
        } else if (label.size() > 4 && label.compare(label.size() - 4, 4, ".lua") == 0) {
            luart::Manifest m; // назва застосунку з @name
            luart::readManifest(it.target, m);
            if (!m.runnable()) // @requires: чого немає на цьому пристрої — не показувати
                continue;
            label = m.title();
            it.lua = true;
        }
        it.label = label;
        items.push_back(it);
        const int i = int(items.size()) - 1;
        menu->add(icon.c_str(), label.c_str(), [this, i] {
            const std::string t = items[size_t(i)].target;
            if (!FileManagerApp::openPath(t))
                ui::notify(std::string(ui::tr("Not found")) + ": " + t);
        });
    }
    if (sel >= 0 && sel < menu->count())
        menu->select(sel, false);
}

void DesktopApp::askRemove(int i) {
    if (i < 0 || i >= int(items.size()))
        return;
    const Item it = items[size_t(i)];
    const bool link = fs::isLink(it.file);
    // Ярлик — просто прибрати; справжній файл у папці робочого столу — це видалення файлу
    ui::ask(ui::tr(link ? "Remove from desktop?" : "Delete file?"), fs::basename(it.target), [this, it](bool yes) {
        if (yes)
            fs::removeAll(it.file);
        rebuild();
    }, false);
}
