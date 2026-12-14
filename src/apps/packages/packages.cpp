#include "packages.h"

#include <atomic>
#include <mutex>

#include <nilka.h>

#include "apps/filemanager/filemanager.h"
#include "apps/luaconfig/luaconfig.h"
#include "apps/textviewer/textviewer.h"
#include "apps/luarunner/luarunner.h"
#include "system/appmanager.h"
#include "system/caps.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/filepicker.h"
#include "system/i18n.h"
#include "system/menuapp.h"
#include "system/lua/manifest.h"
#include "system/notify.h"
#include "system/pkg/pkg.h"
#include "system/shell/shell.h"
#include "system/ui.h"

namespace fs = nilka::fs;
namespace os = nilka::os;

namespace {

std::atomic<bool> working{false};

constexpr uint32_t STACK = 24 * 1024; // хуки install.lua і pkg.lua — повний Lua

// Пакет репозиторію (рядок `pkg avail`)
struct Avail {
    std::string name, version, title, desc;
    std::vector<std::string> missing; // чого з requires немає на пристрої
};

std::mutex repoM;
std::vector<Avail> repo; // за іменем
std::atomic<int> repoGen{0}; // міняється з кожним оновленням списку / кінцем дії
std::atomic<bool> repoLoaded{false};

bool findAvail(const std::string& name, Avail& out) {
    std::lock_guard<std::mutex> g(repoM);
    for (const Avail& a : repo)
        if (a.name == name) {
            out = a;
            return true;
        }
    return false;
}

std::string join(const std::vector<std::string>& v, const char* sep) {
    std::string s;
    for (const std::string& x : v)
        s += (s.empty() ? "" : sep) + x;
    return s;
}

std::vector<std::string> splitBy(const std::string& s, char c) {
    std::vector<std::string> r;
    size_t from = 0;
    for (;;) {
        const size_t p = s.find(c, from);
        r.push_back(s.substr(from, p == std::string::npos ? std::string::npos : p - from));
        if (p == std::string::npos)
            return r;
        from = p + 1;
    }
}

class StringOut : public shell::Output {
public:
    std::string s;
    void write(const char* p, size_t n) override {
        if (s.size() < 64 * 1024)
            s.append(p, n);
    }
};

// Команда оболонки (rom/bin/pkg.lua) -> $?; вивід і помилки — рядками
int runCmd(const std::string& cmd, std::string& out, std::string& err) {
    StringOut o, e;
    const int rc = shell::Shell::runChild(cmd, e, &o, nullptr, "/", shell::Shell::defaultEnv(), [] {
        return false;
    });
    out = o.s;
    err = e.s;
    return rc;
}

// Останній непорожній рядок (повідомлення про помилку pkg.lua), без "pkg: "
std::string lastLine(const std::string& s) {
    const size_t end = s.find_last_not_of("\r\n ");
    if (end == std::string::npos)
        return "";
    const size_t nl = s.find_last_of('\n', end);
    const size_t b = nl == std::string::npos ? 0 : nl + 1;
    std::string l = s.substr(b, end + 1 - b);
    if (l.compare(0, 5, "pkg: ") == 0)
        l.erase(0, 5);
    return l;
}

void loadRepo() {
    std::string out, err;
    runCmd("pkg avail", out, err);
    std::vector<Avail> v;
    for (std::string line : splitBy(out, '\n')) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        const auto f = splitBy(line, '\t');
        if (f.size() < 6 || f[0].empty())
            continue;
        Avail a{f[0], f[1], f[2], f[3], {}};
        if (!f[5].empty())
            a.missing = splitBy(f[5], ',');
        v.push_back(a);
    }
    {
        std::lock_guard<std::mutex> g(repoM);
        repo = std::move(v);
    }
    repoLoaded = true;
}

struct Job {
    enum Kind { Zip, Remove, Command, Reload } kind = Zip;
    std::string zip, name, cmd, okMsg;
    bool force = false, purge = false, reload = false;
};

void jobTask(void* p) {
    std::unique_ptr<Job> j(static_cast<Job*>(p));
    std::string err;
    bool ok = true;
    switch (j->kind) {
    case Job::Zip: {
        pkg::Options o;
        o.force = j->force;
        ok = pkg::install(j->zip, nullptr, o, &err);
        ui::notify(ok ? std::string(ui::tr("Package installed")) : err, ok ? 2000 : 5000);
        break;
    }
    case Job::Remove:
        ok = pkg::remove(j->name, j->purge, nullptr, &err);
        ui::notify(ok ? std::string(ui::tr("Package removed")) : err, ok ? 2000 : 5000);
        break;
    case Job::Command: {
        std::string out;
        ok = runCmd(j->cmd, out, err) == 0;
        const std::string msg = ok ? std::string(ui::tr(j->okMsg.c_str())) : lastLine(err.empty() ? out : err);
        ui::notify(msg.empty() ? std::string(ui::tr("Failed")) : msg, ok ? 2000 : 5000);
        break;
    }
    case Job::Reload:
        break;
    }
    if (j->reload || j->kind == Job::Reload)
        loadRepo();
    working = false;
    repoGen++; // показати зміни (встановлено / видалено / новий список)
}

void startJob(Job* j, const char* progress = nullptr) {
    if (working.exchange(true)) {
        delete j;
        ui::notify(ui::tr("Busy"));
        return;
    }
    if (progress)
        ui::notify(ui::tr(progress));
    repoGen++; // «Завантаження…» замість пунктів
    os::startTask("pkg", jobTask, j, STACK, 1, 0, true); // стек у PSRAM: flash — через проксі fs
}

void runPkg(const std::string& cmd, const char* progress, const char* okMsg, bool reload = false) {
    auto* j = new Job;
    j->kind = Job::Command;
    j->cmd = cmd;
    j->okMsg = okMsg;
    j->reload = reload;
    startJob(j, progress);
}

void ensureRepo() {
    if (!repoLoaded && !working) {
        auto* j = new Job;
        j->kind = Job::Reload;
        startJob(j);
    }
}

// Спитати й встановити з репозиторію (чого бракує — попередити, тоді -f; за замовчуванням «Ні»)
void askInstallRepo(const Avail& a) {
    std::string text = (a.title.empty() ? a.name : a.title) + " " + a.version;
    if (!a.desc.empty())
        text += "\n" + a.desc;
    if (!a.missing.empty())
        text += "\n" + std::string(ui::tr("Not on this device")) + ": " + join(a.missing, ", ");
    const std::string cmd = "pkg install " + std::string(a.missing.empty() ? "" : "-f ") + a.name;
    ui::ask(ui::tr("Install package?"), text, [cmd](bool yes) {
        if (yes)
            runPkg(cmd, "Installing…", "Package installed");
    }, a.missing.empty());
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
    const std::vector<std::string> miss = sys::missing(n.needs);
    if (!miss.empty()) {
        force = true; // користувач бачить попередження і вирішує сам
        text += "\n" + std::string(ui::tr("Not on this device")) + ": " + join(miss, ", ");
    }
    ui::ask(ui::tr(q), text, [zipPath, force](bool yes) {
        if (!yes)
            return;
        auto* j = new Job;
        j->zip = zipPath;
        j->force = force;
        startJob(j, "Installing…");
    }, miss.empty());
    return true;
}

std::string PackagesApp::signature() {
    std::string s = working ? "*" : "";
    s += std::to_string(repoGen.load()) + "|";
    for (const pkg::Info& i : pkg::installed())
        s += i.name + " " + i.version + "|";
    return s;
}

// ---------------------------------------------------------------- список

void PackagesApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(ui::tr("Packages"));
    menu->setBack([this] {
        close();
    });
    ensureRepo();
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

void PackagesApp::rebuild() {
    shown = signature();
    const int sel = menu->count() ? menu->selected() : 0;
    menu->clear();
    const auto all = pkg::installed();
    int upgrades = 0, notInstalled = 0;
    for (const pkg::Info& i : all) {
        const std::string n = i.name;
        std::string ver = i.version;
        Avail a;
        if (findAvail(n, a) && pkg::compareVersions(a.version, i.version) > 0) {
            ver += " > " + a.version;
            upgrades++;
        }
        menu->add(LV_SYMBOL_DRIVE, ui::trPair(title(i).c_str(), ver.c_str()).c_str(), [n] {
            ui::AppManager::open(new PackageApp(n));
        });
    }
    if (all.empty())
        menu->add(LV_SYMBOL_LIST, ui::tr("No packages"));
    {
        std::lock_guard<std::mutex> g(repoM);
        for (const Avail& a : repo) {
            pkg::Info i;
            if (!pkg::get(a.name, i))
                notInstalled++;
        }
    }
    if (upgrades > 0)
        menu->add(LV_SYMBOL_UPLOAD, ui::trPair("Upgrade all", std::to_string(upgrades).c_str()).c_str(), [] {
            runPkg("pkg upgrade", "Upgrading…", "Packages upgraded", true);
        });
    if (repoLoaded)
        menu->add(LV_SYMBOL_DOWNLOAD, ui::trPair("Available", std::to_string(notInstalled).c_str()).c_str(), [] {
            ui::AppManager::open(new RepoApp());
        });
    else
        menu->add(LV_SYMBOL_DOWNLOAD, ui::tr(working ? "Loading…" : "Available"), [] {
            ensureRepo();
        });
    menu->add(LV_SYMBOL_REFRESH, ui::tr("Update lists"), [] {
        runPkg("pkg update", "Updating…", "Lists updated", true);
    });
    menu->add(LV_SYMBOL_PLUS, ui::tr("From file"), [] {
        ui::pickFile(ui::tr("Package"), "", {"zip"}, [](const std::string& p) {
            if (!askInstall(p))
                ui::notify(ui::tr("Not a package"));
        });
    });
    menu->select(sel >= 0 && sel < menu->count() ? sel : 0, false);
}

// ---------------------------------------------------------------- доступні в репозиторіях

void RepoApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(ui::tr("Available"));
    menu->setBack([this] {
        close();
    });
    rebuild();
    timer = lv_timer_create(onTimer, 1000, this);
}

void RepoApp::onDestroy() {
    lv_timer_delete(timer);
}

void RepoApp::onTimer(lv_timer_t* t) {
    auto* self = static_cast<RepoApp*>(lv_timer_get_user_data(t));
    if (PackagesApp::signature() != self->shown)
        self->rebuild();
}

void RepoApp::rebuild() {
    shown = PackagesApp::signature();
    const int sel = menu->count() ? menu->selected() : 0;
    menu->clear();
    std::vector<Avail> list;
    {
        std::lock_guard<std::mutex> g(repoM);
        for (const Avail& a : repo) {
            pkg::Info i;
            if (!pkg::get(a.name, i))
                list.push_back(a);
        }
    }
    for (const Avail& a : list) {
        const std::string t = a.title.empty() ? a.name : a.title;
        menu->add(a.missing.empty() ? LV_SYMBOL_DOWNLOAD : LV_SYMBOL_WARNING,
                  ui::trPair(t.c_str(), a.version.c_str()).c_str(), [a] {
                      askInstallRepo(a);
                  });
    }
    if (list.empty())
        menu->add(LV_SYMBOL_OK, ui::tr("All installed"));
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
    const bool have = pkg::get(self->name, i);
    if (!have && !PackagesApp::busy()) {
        self->close(); // видалено
        return;
    }
    if ((have ? i.version : "-") + "|" + std::to_string(repoGen.load()) != self->shown)
        self->rebuild();
}

void PackageApp::rebuild() {
    pkg::Info i;
    const bool have = pkg::get(name, i);
    shown = (have ? i.version : "-") + "|" + std::to_string(repoGen.load());
    const int sel = menu->count() ? menu->selected() : 0;
    menu->clear();
    if (!have) {
        menu->setTitle(name.c_str());
        menu->add(LV_SYMBOL_WARNING, ui::tr("Not found"));
        return;
    }
    const std::string t = PackagesApp::title(i);
    menu->setTitle(t.c_str());
    // Дії: Налаштування, Скинути стан, Оновити, Видалити; --- ; Деталі (усе інформаційне — окремим меню)
    luart::Manifest m;
    const bool haveManifest = !i.main.empty() && luart::readManifest(i.main, m);
    if (!i.main.empty()) {
        const std::string main = i.main;
        if (haveManifest && !m.config.empty())
            menu->add(LV_SYMBOL_SETTINGS, ui::tr("Settings"), [main] {
                ui::AppManager::open(new LuaConfigApp(main));
            });
        // state — свій у кожного користувача (~/appdata/...); пункт є завжди, без стану — «Стану немає»
        menu->add(LV_SYMBOL_REFRESH, ui::tr("Reset state"), [main, t] {
            LuaConfigApp::askResetState(main, t);
        });
        menu->add(LV_SYMBOL_CLOSE, ui::tr("Clear data"), [main, t] {
            LuaConfigApp::askClearData(main, t);
        });
    }
    Avail a;
    if (findAvail(name, a) && pkg::compareVersions(a.version, i.version) > 0) {
        const std::string cmd = "pkg install " + name;
        menu->add(LV_SYMBOL_UPLOAD, ui::trPair("Upgrade to", a.version.c_str()).c_str(), [cmd] {
            runPkg(cmd, "Upgrading…", "Package upgraded");
        });
    }
    const std::string n = name;
    menu->add(LV_SYMBOL_TRASH, ui::tr("Remove"), [n, t] {
        // Від пакета залежать інші — попередити (без нього вони не працюватимуть)
        const std::vector<std::string> need = pkg::neededBy(n);
        std::string text = t;
        if (!need.empty())
            text += "\n" + std::string(ui::tr("Needed by")) + ": " + join(need, ", ");
        ui::ask(ui::tr("Remove package?"), text, [n](bool yes) {
            if (!yes)
                return;
            auto go = [n](bool purge) {
                auto* j = new Job;
                j->kind = Job::Remove;
                j->name = n;
                j->purge = purge;
                startJob(j, "Removing…");
            };
            if (pkg::dataDirs(n).empty())
                go(false);
            else
                ui::ask(ui::tr("Delete app data too?"), ui::tr("Settings, state and saved files of the app"), go, false);
        }, false);
    });
    menu->addSeparator();
    const std::string desc = haveManifest && !m.desc.empty() ? m.desc : i.desc;
    menu->add(LV_SYMBOL_LIST, ui::tr("Details"), [i, t, desc] {
        auto* d = new ui::MenuApp(t);
        if (!desc.empty())
            d->add(LV_SYMBOL_FILE, ui::tr("Description"), [t, desc] {
                ui::AppManager::open(TextViewerApp::fromText(t, desc));
            });
        d->add(LV_SYMBOL_DRIVE, ui::trPair("Version", i.version.c_str()));
        if (!i.author.empty())
            d->add(LV_SYMBOL_EDIT, ui::trPair("Author", i.author.c_str()));
        if (!i.needs.empty())
            d->add(sys::missing(i.needs).empty() ? LV_SYMBOL_OK : LV_SYMBOL_WARNING, ui::trPair("Needs", join(i.needs, " ").c_str()));
        if (!i.depends.empty())
            d->add(LV_SYMBOL_SHUFFLE, ui::trPair("Depends", join(i.depends, ", ").c_str()));
        const std::vector<std::string> need = pkg::neededBy(i.name);
        if (!need.empty())
            d->add(LV_SYMBOL_SHUFFLE, ui::trPair("Needed by", join(need, ", ").c_str()));
        // Папки: застосунку (/usr/apps/...) і даних (~/appdata/...) — тап відкриває у Files
        std::vector<std::string> dirs;
        if (!i.appDir.empty())
            dirs.push_back(i.appDir);
        for (const std::string& dd : pkg::dataDirs(i.name))
            dirs.push_back(dd);
        for (const std::string& dir : dirs)
            d->add(LV_SYMBOL_DIRECTORY, dir, [dir] {
                FileManagerApp::openReadOnly(dir);
            });
        ui::AppManager::open(d);
    });
    menu->select(sel >= 0 && sel < menu->count() ? sel : 0, false);
}
