#include "desktop.h"

#include <ctype.h>

#include <algorithm>

#include <nilka.h>

#include "apps/filemanager/filemanager.h"
#include "apps/luarunner/luarunner.h"
#include "system/lua/manifest.h"
#include "system/appmanager.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/auth.h"
#include "system/i18n.h"
#include "system/menuapp.h"
#include "system/notify.h"
#include "system/ui.h"
#include "system/users.h"

namespace fs = nilka::fs;

namespace {
std::string lower(std::string s) {
    for (char& c : s)
        c = char(tolower((unsigned char)c));
    return s;
}
} // namespace

std::string DesktopApp::dir() {
    return users::dataDir("desktop");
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
            // Lua: Налаштування, Скинути стан, Прибрати; --- ; Деталі (про застосунок, папки)
            const std::string t = items[size_t(i)].target;
            luart::Manifest m;
            luart::readManifest(t, m);
            auto* app = new ui::MenuApp(m.title());
            ui::MenuApp* a = app;
            if (!m.config.empty())
                app->add(LV_SYMBOL_SETTINGS, ui::tr("Settings"), [a, t] {
                    ui::post([a, t] {
                        a->close();
                        LuaRunnerApp::appInfo("settings", t);
                    });
                });
            {
                const std::string title = m.title();
                app->add(LV_SYMBOL_REFRESH, ui::tr("Reset state"), [t, title] {
                    LuaRunnerApp::appInfo("reset", t, title);
                });
                app->add(LV_SYMBOL_CLOSE, ui::tr("Clear data"), [t, title] {
                    LuaRunnerApp::appInfo("clear", t, title);
                });
            }
            app->add(LV_SYMBOL_TRASH, ui::tr("Remove"), [this, a, i] {
                ui::post([this, a, i] {
                    a->close();
                    askRemove(i);
                });
            });
            app->separator();
            app->add(LV_SYMBOL_LIST, ui::tr("Details"), [t] {
                LuaRunnerApp::appInfo("details", t);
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
        menu->add(LV_SYMBOL_WARNING, ui::tr("No /home"));
        return;
    }
    // Спільний + свій; однакова ціль — один раз (свій ярлик важливіший), далі за назвою
    struct Src {
        std::string file;
        fs::Entry e;
        bool pub;
    };
    std::vector<Src> all;
    for (bool pub : {false, true}) {
        const std::string d = pub ? users::publicDesktop() : dir();
        std::vector<fs::Entry> list;
        fs::list(d, list);
        for (const fs::Entry& e : list)
            all.push_back({fs::join(d, e.name), e, pub});
    }
    std::vector<std::string> seen;
    std::vector<Item> found;
    for (const Src& s : all) {
        const fs::Entry& e = s.e;
        Item it{s.file, s.file, e.dir};
        it.pub = s.pub;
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
        it.icon = icon;
        if (std::find(seen.begin(), seen.end(), it.target) != seen.end())
            continue; // уже є (свій ярлик на те саме)
        seen.push_back(it.target);
        found.push_back(it);
    }
    std::stable_sort(found.begin(), found.end(), [](const Item& a, const Item& b) {
        return lower(a.label) < lower(b.label);
    });
    for (const Item& it : found) {
        items.push_back(it);
        const int i = int(items.size()) - 1;
        menu->add(it.icon.c_str(), it.label.c_str(), [this, i] {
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
    if (it.pub && !users::sessionAdmin()) { // спільний робочий стіл — усім; прибрати — з паролем root
        ui::requireAdmin([this, i] { removeNow(i); });
        return;
    }
    removeNow(i);
}

void DesktopApp::removeNow(int i) {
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
