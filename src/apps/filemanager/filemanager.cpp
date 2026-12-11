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
#include "system/appmanager.h"
#include "system/dialogs/textinput.h"
#include "system/imagecodec.h"
#include "system/menuapp.h"
#include "system/notify.h"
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
        if (!e.dir && TextViewerApp::isTextFile(path)) {
            menu->add(LV_SYMBOL_FILE, ui::tr("View"), [this] {
                const std::string p = path;
                ui::post([this, p] {
                    close();
                    ui::AppManager::open(new TextViewerApp(p));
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
    if (i < 0 || i >= int(roots.size()))
        return;
    const std::string path = roots[size_t(i)];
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
        app->add(LV_SYMBOL_USB, ui::tr("USB drive"), [] {
            ui::AppManager::open(new UsbDriveApp());
        });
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
    menu->add(LV_SYMBOL_PLUS, ui::tr("New folder"), [this] {
        const std::string dir = path;
        ui::AppManager::open(new ui::TextInput(ui::tr("New folder"), "", false, [dir](const std::string& n) {
            if (validName(n))
                fs::mkdir(fs::join(dir, n));
        }));
    });
}

// Плеєр / переглядач зі списком сусідніх файлів того ж роду (гортати в папці)
// Список сусідніх файлів того ж роду (гортання в переглядачах): kind 0 — аудіо, 1 — зображення, 2 — відео
void FileManagerApp::openMedia(int i, int kind) {
    std::vector<std::string> files;
    int index = 0;
    for (int k = 0; k < int(entries.size()); k++) {
        if (entries[k].dir)
            continue;
        const std::string p = fs::join(path, entries[k].name);
        const bool match = kind == 1   ? ui::image::isImagePath(p) || ui::image::isGifPath(p)
                           : kind == 2 ? ui::image::isVideoPath(p)
                                       : nilka::audio::isAudioPath(p);
        if (!match)
            continue;
        if (k == i)
            index = int(files.size());
        files.push_back(p);
    }
    if (kind == 1)
        ui::AppManager::open(new ImageViewerApp(std::move(files), index));
    else if (kind == 2)
        ui::AppManager::open(new VideoPlayerApp(std::move(files), index));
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
        openMedia(i, 0);
    else if (!details && (ui::image::isImagePath(p) || ui::image::isGifPath(p)))
        openMedia(i, 1);
    else if (!details && ui::image::isVideoPath(p))
        openMedia(i, 2);
    else if (!details && TextViewerApp::isTextFile(p))
        ui::AppManager::open(new TextViewerApp(p));
    else
        ui::AppManager::open(new DetailsApp(p));
}
