#include "filemanager.h"

#include <ctype.h>
#include <string.h>

#include "apps/textviewer/textviewer.h"
#include "apps/videoplayer/videoplayer.h"
#include "apps/imageviewer/imageviewer.h"
#include "apps/luarunner/luarunner.h"
#include "apps/madplayer/madplayer.h"
#include "apps/usbdrive/usbdriveapp.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/auth.h"
#include "system/users.h"
#include "system/appmanager.h"
#include "system/dialogs/textinput.h"
#include "system/imagecodec.h"
#include "system/menuapp.h"
#include "system/notify.h"
#include "system/ui.h"
#include "system/i18n.h"
#include "system/caps.h"
#include "system/lua/manifest.h"
#include "system/lua/runtime.h"
#include "system/pkg/pkg.h"

namespace fs = nilka::fs;

namespace {

// Запустити Lua-застосунок; @requires не виконано — спершу спитати (за замовчуванням «Ні»)
void runLua(const std::string& path, std::vector<std::string> args = {}) {
    luart::Manifest m;
    luart::readManifest(path, m);
    const std::vector<std::string> miss = sys::missing(m.needs);
    if (miss.empty()) {
        ui::AppManager::open(new LuaRunnerApp(path, std::move(args)));
        return;
    }
    std::string w;
    for (const std::string& q : miss)
        w += (w.empty() ? "" : ", ") + q;
    ui::ask(ui::tr("Run anyway?"), std::string(ui::tr("Not on this device")) + ": " + w, [path, args](bool yes) {
        if (yes)
            ui::AppManager::open(new LuaRunnerApp(path, args));
    }, false);
}

const char* iconFor(const fs::Entry& e) {
    if (e.dir)
        return LV_SYMBOL_DIRECTORY;
    const size_t dot = e.name.find_last_of('.');
    std::string ext = dot == std::string::npos ? "" : e.name.substr(dot + 1);
    for (char& c : ext)
        c = char(tolower(uint8_t(c)));
    if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "bmp" || ext == "gif")
        return LV_SYMBOL_IMAGE;
    if (ext == "mp3" || ext == "wav" || ext == "ogg" || ext == "mod" || ext == "flac" || ext == "mid" || ext == "midi")
        return LV_SYMBOL_AUDIO;
    if (ext == "lua")
        return LV_SYMBOL_PLAY;
    if (ext == "mjpeg" || ext == "avi" || ext == "mp4")
        return LV_SYMBOL_VIDEO;
    if (ext == "link")
        return LV_SYMBOL_LOOP;
    return LV_SYMBOL_FILE;
}

// Ім'я файлу: без '/', не порожнє, не "." / ".."
bool isLua(const std::string& name) {
    const size_t n = name.size();
    return n > 4 && (name.compare(n - 4, 4, ".lua") == 0 || name.compare(n - 4, 4, ".LUA") == 0);
}


bool validName(const std::string& n) {
    return !n.empty() && n != "." && n != ".." && n.find('/') == std::string::npos;
}

// ---------------------------------------------------------------- деталі файлу / папки

// Зміни файлів з Files — з правами користувача на екрані (без sudo — як він у консолі: не в /etc, чужі домашні...);
// з sudo — як root (адміністратор пристрою)
class AsFilesUser {
public:
    AsFilesUser() : prev(nilka::os::uid()) {
        nilka::os::setUid(users::sessionAdmin() ? users::ROOT_UID : users::sessionUid());
    }
    ~AsFilesUser() {
        nilka::os::setUid(prev);
    }

private:
    int prev;
};

void denied() {
    ui::notify(ui::tr("Permission denied"));
}

class DetailsApp : public ui::App {
public:
    explicit DetailsApp(std::string path, bool readOnly = false) : App("file-details"), path(std::move(path)), ro(readOnly) {
    }

protected:
    void onCreate() override {
        fs::Entry e{};
        fs::stat(path, e);
        menu = std::make_unique<ui::Menu>(screen());
        menu->setTitle(fs::basename(path).c_str());
        menu->setBack([this] {
            close();
        });
        menu->add(iconFor(e), e.dir ? ui::tr("Folder") : fs::formatSize(e.size).c_str());
        if (!e.dir && isLua(path)) {
            // Маніфест (@name, @desc, @config...): «Налаштування», «Скинути стан», «Деталі» (про застосунок)
            luart::Manifest m;
            luart::readManifest(path, m);
            if (!ro && !m.config.empty())
                menu->add(LV_SYMBOL_SETTINGS, ui::tr("Settings"), [this] {
                    LuaRunnerApp::appInfo("settings", path);
                });
            if (!ro) {
                menu->add(LV_SYMBOL_REFRESH, ui::tr("Reset state"), [this] {
                    LuaRunnerApp::appInfo("reset", path, fs::basename(path));
                });
                menu->add(LV_SYMBOL_CLOSE, ui::tr("Clear data"), [this] {
                    LuaRunnerApp::appInfo("clear", path, fs::basename(path));
                });
            }
            menu->add(LV_SYMBOL_LIST, ui::tr("Details"), [this] {
                LuaRunnerApp::appInfo("details", path);
            });
            menu->add(LV_SYMBOL_PLAY, ui::tr("Run"), [this] {
                const std::string p = path;
                ui::post([this, p] {
                    close();
                    runLua(p);
                });
            });
        }
        if (!e.dir && TextViewerApp::isTextFile(path)) {
            menu->add(LV_SYMBOL_FILE, ui::tr("View"), [this] {
                const std::string p = path;
                ui::post([this, p] {
                    close();
                    ui::AppManager::open(new TextViewerApp(p));
                });
            });
        }
        if (ro)
            return; // лише перегляд
        if (fs::mounted(fs::HOME) && fs::parent(path) != users::dataDir("desktop"))
            menu->add(LV_SYMBOL_HOME, ui::tr("To desktop"), [this] {
                AsFilesUser as;
                const std::string l = fs::makeLink(users::dataDir("desktop", true), path);
                ui::notify(l.empty() ? ui::tr("Can't write") : ui::tr("Added to desktop"));
            });
        menu->add(LV_SYMBOL_EDIT, ui::tr("Rename"), [this] {
            const std::string p = path;
            ui::post([this, p] {
                close();
                ui::AppManager::open(new ui::TextInput(ui::tr("Rename"), fs::basename(p), false, [p](const std::string& name) {
                    AsFilesUser as;
                    if (validName(name) && name != fs::basename(p) && !fs::rename(p, fs::join(fs::parent(p), name)))
                        denied();
                }));
            });
        });
        menu->add(LV_SYMBOL_TRASH, ui::tr("Delete"), [this, dir = e.dir] {
            const std::string p = path;
            ui::ask(ui::tr(dir ? "Delete folder?" : "Delete file?"), fs::basename(p), [this, p](bool yes) {
                if (!yes)
                    return;
                AsFilesUser as;
                if (!fs::removeAll(p))
                    denied();
                close(); // деталі видаленого — назад до списку
            }, false);
        });
    }

    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    std::string path;
    std::unique_ptr<ui::Menu> menu;
    bool ro = false;
};

} // namespace

// ---------------------------------------------------------------- список

void FileManagerApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setBack([this] {
        close();
    });
    reload();
}

void FileManagerApp::onShow() {
    // Повернулись із деталей / вводу — вміст міг змінитись
    if (shown++) // перший onShow — одразу після onCreate
        reload();
}

bool FileManagerApp::onEvent(const nilka::Event& e) {
    if (e.action == nilka::Action::Menu) {
        if (path.empty())
            openVolumeInfo(menu->selected());
        else
            openEntry(menu->selected(), true);
        return true;
    }
    return menu->handle(e);
}

void FileManagerApp::reload() {
    const int sel = menu->selected();
    menu->clear();
    if (path.empty())
        buildRoot();
    else
        buildDir();
    if (sel >= 0)
        menu->select(sel < menu->count() ? sel : menu->count() - 1, false);
}

void FileManagerApp::buildRoot() {
    menu->setTitle(ui::tr("Files"));
    // Як у ФС (ls /): home/, sd/, flash/, etc/ і інші bind-цілі в корені; «/» в кінці — папка (як ls -F)
    for (const std::string& p : fs::roots()) {
        fs::Entry st;
        const bool ok = fs::mounted(p.c_str()) && fs::stat(p, st);
        const bool dir = !ok || st.dir;
        std::string text = p.substr(1) + (dir ? "/" : "");
        if (!ok)
            text += std::string("\t") + ui::tr("none");
        const char* icon = p == fs::HOME ? LV_SYMBOL_HOME : p == fs::SD ? LV_SYMBOL_SD_CARD : p == fs::FLASH ? LV_SYMBOL_DRIVE
                         : dir ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_FILE;
        menu->add(icon, text.c_str(), [this, p, dir] {
            if (!fs::mounted(p.c_str()) && !(p == fs::SD && fs::mountSd())) {
                ui::post([this] {
                    reload(); // ще раз не вийшло — лишаємо "none"
                });
                return;
            }
            if (dir)
                ui::AppManager::open(new FileManagerApp(p));
            else
                ui::notify(fs::real(p));
        });
    }
}

// Властивості тому (Flash / SD): обсяг, зайнято, вільно; для SD — ще «USB drive» (SD як флешка для ПК)
void FileManagerApp::openVolumeInfo(int i) {
    const std::vector<std::string> roots = fs::roots();
    if (i >= 0 && i < int(roots.size()))
        openVolume(roots[size_t(i)]);
}

void FileManagerApp::openVolume(const std::string& path) {
    const char* vol = fs::volumeOf(path);
    auto* app = new ui::MenuApp(path);
    for (const fs::Mount& m : fs::mounts())
        if (m.target == path) // bind: куди вказує, ro
            app->add(LV_SYMBOL_DIRECTORY, m.readOnly ? m.source + "\tro" : m.source);
    fs::Info inf;
    if (vol && fs::info(vol, inf)) {
        app->add(LV_SYMBOL_DRIVE, std::string(ui::tr("Total")) + "\t" + fs::formatSize(inf.total));
        app->add(LV_SYMBOL_FILE, std::string(ui::tr("Used")) + "\t" + fs::formatSize(inf.used));
        app->add(LV_SYMBOL_OK, std::string(ui::tr("Free")) + "\t" + fs::formatSize(inf.total - inf.used));
    } else {
        app->add(LV_SYMBOL_WARNING, ui::tr(fs::mounted(path.c_str()) ? "No info" : "Not mounted"));
    }
    if (path == fs::SD && nilka::usbdrive::available())
        app->add(LV_SYMBOL_USB, ui::tr("USB drive"), ui::adminOnly([] {
            ui::AppManager::open(new UsbDriveApp());
        }));
    if (path == fs::SD)
        app->add(LV_SYMBOL_TRASH, ui::tr("Format"), ui::adminOnly([] {
            ui::ask(ui::tr("Format SD card?"), ui::tr("All files will be erased"), [](bool yes) {
                if (!yes)
                    return;
                ui::notify(ui::tr("Formatting…"), 1500);
                nilka::os::startTask("format", [](void*) { // довго (секунди): не в LVGL-таску
                    const bool ok = fs::formatSd();
                    ui::notify(ui::tr(ok ? "SD card formatted" : "Format failed"), 2500,
                               ok ? ui::NotifyKind::Info : ui::NotifyKind::Error);
                }, nullptr, 6 * 1024, 1, -1);
            }, false);
        }));
    ui::AppManager::open(app);
}

void FileManagerApp::buildDir() {
    menu->setTitle(path.c_str()); // повний шлях, як у консолі
    if (!fs::list(path, entries)) {
        entries.clear();
        menu->add(LV_SYMBOL_WARNING, ui::tr("Can't open"));
        return;
    }
    for (int i = 0; i < int(entries.size()); i++) {
        const std::string text = entries[i].dir ? entries[i].name + "/" : entries[i].name;
        menu->add(iconFor(entries[i]), text.c_str(), [this, i] {
            openEntry(i, false);
        });
    }
    if (ro)
        return;
    menu->add(LV_SYMBOL_PLUS, ui::tr("New folder"), [this] {
        const std::string dir = path;
        ui::AppManager::open(new ui::TextInput(ui::tr("New folder"), "", false, [dir](const std::string& n) {
            AsFilesUser as;
            if (validName(n) && !fs::mkdir(fs::join(dir, n)))
                denied();
        }));
    });
}

namespace {

// Список сусідніх файлів того ж роду (гортання в переглядачах): kind 0 — аудіо, 1 — зображення, 2 — відео
bool sameKind(const std::string& p, int kind) {
    return kind == 1   ? ui::image::isImagePath(p) || ui::image::isGifPath(p)
           : kind == 2 ? ui::image::isVideoPath(p)
                       : nilka::audio::isAudioPath(p);
}

void openMedia(const std::string& path, int kind) {
    std::vector<std::string> files;
    int index = 0;
    std::vector<fs::Entry> list;
    fs::list(fs::parent(path), list);
    for (const fs::Entry& e : list) {
        const std::string p = fs::join(fs::parent(path), e.name);
        if (e.dir || !sameKind(p, kind))
            continue;
        if (p == path)
            index = int(files.size());
        files.push_back(p);
    }
    if (files.empty())
        files.push_back(path);
    if (kind == 1)
        ui::AppManager::open(new ImageViewerApp(std::move(files), index));
    else if (kind == 2)
        ui::AppManager::open(new VideoPlayerApp(std::move(files), index));
    else
        ui::AppManager::open(new MadPlayerApp(std::move(files), index));
}

} // namespace

const char* FileManagerApp::typeIcon(const std::string& name, bool dir) {
    return iconFor(fs::Entry{fs::basename(name), dir, 0});
}

std::string FileManagerApp::iconOf(const std::string& path, bool dir) {
    if (!dir && isLua(path)) {
        luart::Manifest m;
        luart::readManifest(path, m);
        return luart::iconFor(m);
    }
    return iconFor(fs::Entry{fs::basename(path), dir, 0});
}

void FileManagerApp::openDetails(const std::string& p) {
    ui::AppManager::open(new DetailsApp(p));
}

void FileManagerApp::openReadOnly(const std::string& dir) {
    ui::AppManager::open(new FileManagerApp(dir, true));
}

namespace {
bool isZip(const std::string& p) {
    if (p.size() < 5)
        return false;
    std::string e = p.substr(p.size() - 4);
    for (char& c : e)
        c = char(tolower(static_cast<unsigned char>(c)));
    return e == ".zip";
}

// Пакет nilka: zip з install.lua (інший zip — відкриється як звичайний файл)
bool isPackage(const std::string& p) {
    pkg::Info i;
    std::string err;
    return pkg::readPackage(p, i, &err) || (err.find("install.lua") != std::string::npos && err.find("no install.lua") != 0);
}
} // namespace

bool FileManagerApp::openPath(const std::string& p) {
    fs::Entry e;
    if (!fs::stat(p, e))
        return false;
    if (e.dir)
        ui::AppManager::open(new FileManagerApp(p));
    else if (fs::isLink(p)) {
        const std::string t = fs::readLink(p);
        if (t.empty() || t == p || fs::isLink(t)) // ярлик на ярлик — ні (без циклів)
            return false;
        const std::string args = fs::readLinkArgs(p);
        if (!args.empty() && isLua(t)) { // ярлик з аргументами: lua-скрипт з arg / ...
            fs::Entry te;
            if (!fs::stat(t, te) || te.dir)
                return false;
            runLua(t, luart::splitArgs(args));
        } else if (!openPath(t)) {
            return false;
        }
    } else if (isLua(p))
        runLua(p);
    else if (isZip(p) && isPackage(p)) // пакет nilka — Settings -> Пакети спитає й встановить (пароль — там)
        LuaRunnerApp::launch("/rom/apps/packages/packages.lua", {"install", p});
    else if (nilka::audio::isAudioPath(p))
        openMedia(p, 0);
    else if (ui::image::isImagePath(p) || ui::image::isGifPath(p))
        openMedia(p, 1);
    else if (ui::image::isVideoPath(p))
        openMedia(p, 2);
    else if (TextViewerApp::isTextFile(p))
        ui::AppManager::open(new TextViewerApp(p));
    else
        ui::AppManager::open(new DetailsApp(p));
    return true;
}

void FileManagerApp::openEntry(int i, bool details) {
    if (i < 0 || i >= int(entries.size()))
        return;
    const std::string p = fs::join(path, entries[i].name);
    if (details || (ro && !entries[i].dir && fs::isLink(p)))
        ui::AppManager::open(new DetailsApp(p, ro));
    else if (ro && entries[i].dir)
        ui::AppManager::open(new FileManagerApp(p, true));
    else if (!openPath(p))
        ui::notify(ui::tr("Not found"));
}
