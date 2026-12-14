#include "luaconfig.h"

#include <nilka.h>

#include <stdlib.h>

#include "apps/filemanager/filemanager.h"
#include "apps/textviewer/textviewer.h"
#include "system/appmanager.h"
#include "system/caps.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/colorpicker.h"
#include "system/dialogs/numberinput.h"
#include "system/dialogs/textinput.h"
#include "system/i18n.h"
#include "system/menuapp.h"
#include "system/notify.h"
#include "system/ui.h"

namespace fs = nilka::fs;

LuaConfigApp::LuaConfigApp(std::string script) : App("lua-config") {
    luart::readManifest(script, m);
    values = luart::loadConfig(m);
}

std::string LuaConfigApp::iconFor(const luart::Manifest& m) {
    if (!m.icon.empty()) {
        fs::Entry st;
        if (m.icon[0] == '/' && fs::stat(m.icon, st) && !st.dir)
            return m.icon;
        if (const char* s = luart::symbolByName(m.icon))
            return s;
    }
    return LV_SYMBOL_PLAY;
}

bool LuaConfigApp::hasState(const std::string& script) {
    nilka::fs::Entry e;
    return nilka::fs::stat(luart::dataPath(script, ".state"), e);
}

void LuaConfigApp::askResetState(const std::string& script, const std::string& title, std::function<void(bool)> done) {
    if (!hasState(script)) { // пункт є завжди (як «Очистити дані» в Android); стану ще немає — нічого скидати
        ui::notify(ui::tr("No saved state"));
        if (done)
            done(false);
        return;
    }
    ui::ask(ui::tr("Reset state?"), title + "\n" + ui::tr("Progress and records will be deleted"), [script, done](bool yes) {
        if (yes) {
            nilka::fs::remove(luart::dataPath(script, ".state"));
            ui::notify(ui::tr("State reset"));
        }
        if (done)
            done(yes);
    }, false);
}

std::vector<std::pair<std::string, std::string>> LuaConfigApp::aboutRows(const luart::Manifest& m) {
    std::vector<std::pair<std::string, std::string>> r;
    if (!m.name.empty())
        r.push_back({iconFor(m), m.name});
    if (!m.author.empty())
        r.push_back({LV_SYMBOL_EDIT, std::string(ui::tr("Author")) + "\t" + m.author});
    if (!m.version.empty())
        r.push_back({LV_SYMBOL_FILE, std::string(ui::tr("Version")) + "\t" + m.version});
    if (!m.desc.empty())
        r.push_back({LV_SYMBOL_LIST, m.desc});
    if (!m.needs.empty()) {
        std::string v;
        for (const std::string& q : m.needs)
            v += (v.empty() ? "" : " ") + q;
        const std::vector<std::string> miss = sys::missing(m.needs);
        r.push_back({miss.empty() ? LV_SYMBOL_OK : LV_SYMBOL_WARNING, std::string(ui::tr("Needs")) + "\t" + v});
        if (!miss.empty()) {
            std::string w;
            for (const std::string& q : miss)
                w += (w.empty() ? "" : ", ") + q;
            r.push_back({LV_SYMBOL_WARNING, std::string(ui::tr("Missing")) + "\t" + w});
        }
    }
    return r;
}

ui::App* LuaConfigApp::makeDetails(const std::string& script) {
    luart::Manifest m;
    luart::readManifest(script, m);
    const std::string title = m.title();
    auto* d = new ui::MenuApp(title);
    if (!m.desc.empty()) {
        const std::string desc = m.desc;
        d->add(LV_SYMBOL_FILE, ui::tr("Description"), [title, desc] {
            ui::AppManager::open(TextViewerApp::fromText(title, desc));
        });
    }
    for (const auto& r : aboutRows(m))
        if (r.second != m.desc && r.second != m.name) // назва — у заголовку, опис — окремо
            d->add(r.first.c_str(), r.second);
    // Застосунок-папка ("x/x.lua") — її папка, інакше сам файл; дані — ~/appdata/... (якщо вже є)
    const std::string dir = nilka::fs::parent(script);
    const bool appFolder = nilka::fs::basename(dir) + ".lua" == nilka::fs::basename(script);
    std::vector<std::string> paths{appFolder ? dir : script};
    const std::string data = luart::appDir(script, false);
    nilka::fs::Entry e;
    if (!data.empty() && nilka::fs::stat(data, e))
        paths.push_back(data);
    for (const std::string& p : paths)
        d->add(LV_SYMBOL_DIRECTORY, p, [p, script] { // файл скрипта — відкрити його папку, а не запустити
            FileManagerApp::openReadOnly(p == script ? nilka::fs::parent(p) : p);
        });
    return d;
}

void LuaConfigApp::askClearData(const std::string& script, const std::string& title, std::function<void(bool)> done) {
    const std::string dir = luart::appDir(script, false);
    nilka::fs::Entry e;
    if (dir.empty() || !nilka::fs::stat(dir, e)) {
        ui::notify(ui::tr("No app data"));
        if (done)
            done(false);
        return;
    }
    ui::ask(ui::tr("Clear app data?"), title + "\n" + ui::tr("Settings, state and saved files of the app"), [dir, done](bool yes) {
        if (yes)
            ui::notify(ui::tr(nilka::fs::removeAll(dir) ? "Data cleared" : "Can't delete"));
        if (done)
            done(yes);
    }, false);
}

static const char* typeIcon(const std::string& t) {
    if (t == "bool")
        return LV_SYMBOL_OK;
    if (t == "select")
        return LV_SYMBOL_LIST;
    if (t == "number")
        return LV_SYMBOL_PLUS;
    if (t == "password")
        return LV_SYMBOL_EYE_CLOSE;
    if (t == "color")
        return LV_SYMBOL_TINT;
    return LV_SYMBOL_EDIT;
}

std::string LuaConfigApp::itemText(int i) const {
    const luart::ConfigField& f = m.config[size_t(i)];
    std::string v = luart::displayValue(f, values.at(f.key));
    if (f.type == "bool")
        v = ui::tr(v.c_str()); // on / off
    return f.label + "\t" + v;
}

void LuaConfigApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(m.title().c_str());
    menu->setBack([this] {
        close();
    });
    for (int i = 0; i < int(m.config.size()); i++)
        menu->add(typeIcon(m.config[size_t(i)].type), itemText(i).c_str(), [this, i] {
            edit(i);
        });
    if (!m.config.empty())
        menu->add(LV_SYMBOL_REFRESH, ui::tr("Reset all"), [this] {
            askReset();
        });
    else
        menu->add(LV_SYMBOL_WARNING, ui::tr("No settings"));
    // Інформація (рядки без дії)
    for (const auto& r : aboutRows(m))
        menu->add(r.first.c_str(), r.second.c_str());
}

bool LuaConfigApp::onEvent(const nilka::Event& e) {
    if (e.action == nilka::Action::Menu) {
        const int i = menu->selected();
        if (i >= 0 && i < int(m.config.size()) && !m.config[size_t(i)].help.empty())
            ui::notify(m.config[size_t(i)].help, 5000);
        return true;
    }
    return menu->handle(e);
}

void LuaConfigApp::set(int i, const std::string& value) {
    const luart::ConfigField& f = m.config[size_t(i)];
    const std::string v = luart::normalize(f, value);
    if (values[f.key] == v)
        return;
    values[f.key] = v;
    dirty = true;
    if (!luart::saveConfig(m, values))
        ui::notify(ui::tr("Can't write"));
    menu->setText(i, itemText(i).c_str());
}

void LuaConfigApp::edit(int i) {
    const luart::ConfigField& f = m.config[size_t(i)];
    const std::string cur = values[f.key];
    if (f.type == "bool") {
        set(i, cur == "true" ? "false" : "true");
    } else if (f.type == "select") {
        auto* app = new ui::MenuApp(f.label);
        ui::MenuApp* a = app;
        for (size_t k = 0; k < f.options.size(); k++) {
            const std::string o = f.options[k];
            const std::string label = k < f.optionLabels.size() ? f.optionLabels[k] : o;
            app->add(o == cur ? LV_SYMBOL_OK : "", label, [this, i, a, o] {
                set(i, o);
                a->close();
            });
        }
        ui::AppManager::open(app);
    } else if (f.type == "number") {
        ui::NumberSpec s;
        s.value = atof(cur.c_str());
        s.min = f.min;
        s.max = f.max;
        s.hasMin = f.hasMin;
        s.hasMax = f.hasMax;
        s.step = f.step;
        s.unit = f.unit;
        s.help = f.help;
        ui::pickNumber(f.label, s, [this, i](double v) {
            char b[32];
            snprintf(b, sizeof(b), "%.10g", v);
            set(i, b);
        });
    } else if (f.type == "color") {
        ui::pickColor(f.label, uint32_t(strtoul(cur.c_str() + 1, nullptr, 16)), [this, i](uint32_t rgb) {
            char b[8];
            snprintf(b, sizeof(b), "#%06X", unsigned(rgb));
            set(i, b);
        });
    } else { // text / password
        ui::AppManager::open(new ui::TextInput(f.label, cur, f.type == "password", [this, i](const std::string& s) {
            set(i, s);
        }));
    }
}

void LuaConfigApp::askReset() {
    ui::ask(ui::tr("Reset to defaults?"), m.title(), [this](bool yes) {
        if (!yes)
            return;
        for (int i = 0; i < int(m.config.size()); i++)
            set(i, m.config[size_t(i)].def);
    }, false);
}
