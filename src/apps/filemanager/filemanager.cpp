#include "filemanager.h"

#include <ctype.h>
#include <string.h>

#include "apps/imageviewer/imageviewer.h"
#include "apps/luarunner/luarunner.h"
#include "apps/madplayer/madplayer.h"
#include "apps/usbdrive/usbdriveapp.h"
#include "system/dialogs/ask.h"
#include "system/appmanager.h"
#include "system/dialogs/textinput.h"
#include "system/imagecodec.h"
#include "system/menuapp.h"
#include "system/ui.h"
#include "system/i18n.h"

namespace fs = nilka::fs;

namespace {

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

class DetailsApp : public ui::App {
public:
    explicit DetailsApp(std::string path) : App("file-details"), path(std::move(path)) {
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
            menu->add(LV_SYMBOL_PLAY, ui::tr("Run"), [this] {
                const std::string p = path;
                ui::post([this, p] {
                    close();
                    ui::AppManager::open(new LuaRunnerApp(p));
                });
            });
        }
        menu->add(LV_SYMBOL_EDIT, ui::tr("Rename"), [this] {
            const std::string p = path;
            ui::post([this, p] {
                close();
                ui::AppManager::open(new ui::TextInput(ui::tr("Rename"), fs::basename(p), false, [p](const std::string& name) {
                    if (validName(name) && name != fs::basename(p))
                        fs::rename(p, fs::join(fs::parent(p), name));
                }));
            });
        });
        menu->add(LV_SYMBOL_TRASH, ui::tr("Delete"), [this, dir = e.dir] {
            const std::string p = path;
            ui::ask(ui::tr(dir ? "Delete folder?" : "Delete file?"), fs::basename(p), [this, p](bool yes) {
                if (!yes)
                    return;
                if (!fs::removeAll(p))
                    nilka::os::log("[files] can't delete %s\n", p.c_str());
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
    struct Root {
        const char* icon;
        const char* name;
        const char* path;
    };
    static const Root roots[] = {{LV_SYMBOL_DRIVE, "Flash", fs::FLASH}, {LV_SYMBOL_SD_CARD, "SD card", fs::SD}};
    for (const Root& r : roots) {
        std::string text = ui::tr(r.name);
        if (!fs::mounted(r.path))
            text += std::string("\t") + ui::tr("none");
        const char* p = r.path;
        menu->add(r.icon, text.c_str(), [this, p] {
            if (!fs::mounted(p) && !(strcmp(p, fs::SD) == 0 && fs::mountSd())) {
                ui::post([this] {
                    reload(); // ще раз не вийшло — лишаємо "none"
                });
                return;
            }
            ui::AppManager::open(new FileManagerApp(p));
        });
    }
}

// Властивості тому (Flash / SD): обсяг, зайнято, вільно; для SD — ще «USB drive» (SD як флешка для ПК)
void FileManagerApp::openVolumeInfo(int i) {
    static const char* const paths[] = {fs::FLASH, fs::SD};
    static const char* const names[] = {"Flash", "SD card"};
    if (i < 0 || i > 1)
        return;
    auto* app = new ui::MenuApp(ui::tr(names[i]));
    fs::Info inf;
    if (fs::info(paths[i], inf)) {
        app->add(LV_SYMBOL_DRIVE, std::string(ui::tr("Total")) + "\t" + fs::formatSize(inf.total));
        app->add(LV_SYMBOL_FILE, std::string(ui::tr("Used")) + "\t" + fs::formatSize(inf.used));
        app->add(LV_SYMBOL_OK, std::string(ui::tr("Free")) + "\t" + fs::formatSize(inf.total - inf.used));
    } else {
        app->add(LV_SYMBOL_WARNING, ui::tr(fs::mounted(paths[i]) ? "No info" : "Not mounted"));
    }
    if (paths[i] == fs::SD && nilka::usbdrive::available())
        app->add(LV_SYMBOL_USB, ui::tr("USB drive"), [] {
            ui::AppManager::open(new UsbDriveApp());
        });
    ui::AppManager::open(app);
}

void FileManagerApp::buildDir() {
    const std::string name = path == fs::FLASH ? std::string("Flash") : path == fs::SD ? std::string(ui::tr("SD card")) : fs::basename(path);
    menu->setTitle(name.c_str());
    if (!fs::list(path, entries)) {
        entries.clear();
        menu->add(LV_SYMBOL_WARNING, ui::tr("Can't open"));
        return;
    }
    for (int i = 0; i < int(entries.size()); i++) {
        menu->add(iconFor(entries[i]), entries[i].name.c_str(), [this, i] {
            openEntry(i, false);
        });
    }
    menu->add(LV_SYMBOL_PLUS, ui::tr("New folder"), [this] {
        const std::string dir = path;
        ui::AppManager::open(new ui::TextInput(ui::tr("New folder"), "", false, [dir](const std::string& n) {
            if (validName(n))
                fs::mkdir(fs::join(dir, n));
        }));
    });
}

// Плеєр / переглядач зі списком сусідніх файлів того ж роду (гортати в папці)
void FileManagerApp::openMedia(int i, bool image) {
    std::vector<std::string> files;
    int index = 0;
    for (int k = 0; k < int(entries.size()); k++) {
        if (entries[k].dir)
            continue;
        const std::string p = fs::join(path, entries[k].name);
        if (image ? !ui::image::isImagePath(p) : !nilka::audio::isAudioPath(p))
            continue;
        if (k == i)
            index = int(files.size());
        files.push_back(p);
    }
    if (image)
        ui::AppManager::open(new ImageViewerApp(std::move(files), index));
    else
        ui::AppManager::open(new MadPlayerApp(std::move(files), index));
}

void FileManagerApp::openEntry(int i, bool details) {
    if (i < 0 || i >= int(entries.size()))
        return;
    const std::string p = fs::join(path, entries[i].name);
    if (entries[i].dir && !details)
        ui::AppManager::open(new FileManagerApp(p));
    else if (!details && isLua(entries[i].name))
        ui::AppManager::open(new LuaRunnerApp(p));
    else if (!details && nilka::audio::isAudioPath(p))
        openMedia(i, false);
    else if (!details && ui::image::isImagePath(p))
        openMedia(i, true);
    else
        ui::AppManager::open(new DetailsApp(p));
}
