#include "packages.h"

#include <atomic>

#include <nilka.h>

#include "apps/luaconfig/luaconfig.h"
#include "apps/luarunner/luarunner.h"
#include "system/appmanager.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/filepicker.h"
#include "system/i18n.h"
#include "system/lua/manifest.h"
#include "system/notify.h"
#include "system/pkg/pkg.h"
#include "system/ui.h"

namespace fs = nilka::fs;
namespace os = nilka::os;

namespace {

std::atomic<bool> working{false};

constexpr uint32_t STACK = 24 * 1024; // хуки install.lua — повний Lua

struct Job {
    std::string zip, name;
    bool install = true, force = false, purge = false;
};

void jobTask(void* p) {
    std::unique_ptr<Job> j(static_cast<Job*>(p));
    std::string err;
    bool ok;
    if (j->install) {
        pkg::Options o;
        o.force = j->force;
        ok = pkg::install(j->zip, nullptr, o, &err);
        ui::notify(ok ? std::string(ui::tr("Package installed")) : err, ok ? 2000 : 5000);
    } else {
        ok = pkg::remove(j->name, j->purge, nullptr, &err);
        ui::notify(ok ? std::string(ui::tr("Package removed")) : err, ok ? 2000 : 5000);
    }
    working = false;
}

void startJob(Job* j) {
    if (working.exchange(true)) {
        delete j;
        ui::notify(ui::tr("Busy"));
        return;
    }
    ui::notify(ui::tr(j->install ? "Installing…" : "Removing…"));
    os::startTask("pkg", jobTask, j, STACK, 1, 0, true); // стек у PSRAM: flash — через проксі fs
}

} // namespace

bool PackagesApp::busy() {
    return working;
}

std::string PackagesApp::title(const pkg::Info& i) {
    if (!i.main.empty()) {
        luart::Manifest m;
        if (luart::readManifest(i.main, m) && !m.name.empty())
            return m.name;
    }
    return i.title.empty() ? i.name : i.title;
}

bool PackagesApp::askInstall(const std::string& zipPath) {
    pkg::Info n, cur;
    std::string err;
    if (!pkg::readPackage(zipPath, n, &err)) {
        if (err.find("install.lua") == std::string::npos || err.find("no install.lua") == 0)
            return false; // не пакет
        ui::notify(err, 5000);
        return true;
    }
    const std::string name = n.title.empty() ? n.name : n.title;
    std::string text = name + " " + n.version;
    if (!n.desc.empty())
        text += "\n" + n.desc;
    const char* q = "Install package?";
    bool force = false;
    if (pkg::get(n.name, cur)) {
        const int c = pkg::compareVersions(n.version, cur.version);
        q = c > 0 ? "Upgrade package?" : c == 0 ? "Reinstall package?" : "Install older version?";
        force = c <= 0;
        text += "\n" + std::string(ui::tr("Installed")) + ": " + cur.version;
    }
    ui::ask(ui::tr(q), text, [zipPath, force](bool yes) {
        if (!yes)
            return;
        auto* j = new Job;
        j->zip = zipPath;
        j->force = force;
        startJob(j);
    });
    return true;
}

// ---------------------------------------------------------------- список

void PackagesApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(ui::tr("Packages"));
    menu->setBack([this] {
        close();
    });
    rebuild();
    timer = lv_timer_create(onTimer, 1000, this);
}

void PackagesApp::onDestroy() {
    lv_timer_delete(timer);
}

void PackagesApp::onTimer(lv_timer_t* t) {
    auto* self = static_cast<PackagesApp*>(lv_timer_get_user_data(t));
    if (signature() != self->shown)
        self->rebuild();
}

std::string PackagesApp::signature() {
    std::string s = working ? "*" : "";
    for (const pkg::Info& i : pkg::installed())
        s += i.name + " " + i.version + "|";
    return s;
}

void PackagesApp::rebuild() {
    shown = signature();
    const int sel = menu->count() ? menu->selected() : 0;
    menu->clear();
    const auto all = pkg::installed();
    for (const pkg::Info& i : all) {
        const std::string n = i.name;
        menu->add(LV_SYMBOL_DRIVE, ui::trPair(title(i).c_str(), i.version.c_str()).c_str(), [n] {
            ui::AppManager::open(new PackageApp(n));
        });
    }
    if (all.empty())
        menu->add(LV_SYMBOL_LIST, ui::tr("No packages"));
    menu->add(LV_SYMBOL_PLUS, ui::tr("Install from file"), [] {
        ui::pickFile(ui::tr("Package"), "", {"zip"}, [](const std::string& p) {
            if (!askInstall(p))
                ui::notify(ui::tr("Not a package"));
        });
    });
    menu->select(sel >= 0 && sel < menu->count() ? sel : 0, false);
}

// ---------------------------------------------------------------- сторінка пакета

void PackageApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setBack([this] {
        close();
    });
    rebuild();
    timer = lv_timer_create(onTimer, 1000, this);
}

void PackageApp::onDestroy() {
    lv_timer_delete(timer);
}

void PackageApp::onTimer(lv_timer_t* t) {
    auto* self = static_cast<PackageApp*>(lv_timer_get_user_data(t));
    pkg::Info i;
    const std::string sig = pkg::get(self->name, i) ? i.version : "-";
    if (sig != self->shown) {
        if (sig == "-" && !PackagesApp::busy()) {
            self->close(); // видалено
            return;
        }
        self->rebuild();
    }
}

void PackageApp::rebuild() {
    pkg::Info i;
    const bool have = pkg::get(name, i);
    shown = have ? i.version : "-";
    menu->clear();
    if (!have) {
        menu->setTitle(name.c_str());
        menu->add(LV_SYMBOL_WARNING, ui::tr("Not found"));
        return;
    }
    const std::string t = PackagesApp::title(i);
    menu->setTitle(t.c_str());
    if (!i.main.empty()) {
        const std::string main = i.main;
        menu->add(LV_SYMBOL_PLAY, ui::tr("Open"), [main] {
            ui::AppManager::open(new LuaRunnerApp(main));
        });
        luart::Manifest m;
        if (luart::readManifest(main, m) && !m.config.empty())
            menu->add(LV_SYMBOL_SETTINGS, ui::tr("Settings"), [main] {
                ui::AppManager::open(new LuaConfigApp(main));
            });
        if (!m.desc.empty())
            i.desc = m.desc;
    }
    if (!i.desc.empty())
        menu->add(LV_SYMBOL_LIST, i.desc.c_str());
    menu->add(LV_SYMBOL_DRIVE, ui::trPair("Version", i.version.c_str()).c_str());
    if (!i.author.empty())
        menu->add(LV_SYMBOL_EDIT, ui::trPair("Author", i.author.c_str()).c_str());
    if (!i.appDir.empty())
        menu->add(LV_SYMBOL_DIRECTORY, i.appDir.c_str());
    const std::string n = name;
    menu->add(LV_SYMBOL_TRASH, ui::tr("Remove"), [n, t] {
        ui::ask(ui::tr("Remove package?"), t, [n](bool yes) {
            if (!yes)
                return;
            auto go = [n](bool purge) {
                auto* j = new Job;
                j->install = false;
                j->name = n;
                j->purge = purge;
                startJob(j);
            };
            if (pkg::dataDirs(n).empty())
                go(false);
            else
                ui::ask(ui::tr("Delete app data too?"), ui::tr("Settings, state and saved files of the app"), go, false);
        }, false);
    });
    menu->select(0, false);
}
