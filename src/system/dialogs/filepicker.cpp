#include "apps/filemanager/filemanager.h"
#include "filepicker.h"

#include <lvgl.h>
#include <nilka.h>

#include <algorithm>
#include <ctype.h>
#include <memory>

#include "system/appmanager.h"
#include "system/i18n.h"
#include "system/ui.h"
#include "system/users.h"
#include "system/widgets/menu.h"

namespace ui {

namespace {

namespace fs = nilka::fs;


std::string lower(std::string s) {
    for (char& c : s)
        c = char(tolower(static_cast<unsigned char>(c)));
    return s;
}

class FilePickerApp : public App {
public:
    FilePickerApp(std::string title, std::string dir, std::vector<std::string> exts, bool folder, PickCallback cb, const std::string& who)
        : App("file picker"), title(std::move(title)), dir(std::move(dir)), folder(folder), cb(std::move(cb)) {
        if (!who.empty()) {
            key = memoryKey(who + (folder ? "/" : ""));
            if (this->dir.empty())
                this->dir = users::prefString(PREFS, key.c_str());
        }
        for (auto& e : exts)
            this->exts.push_back(lower(e));
        // dir — поточний вибір: файл (чи папка в режимі папки) — відкрити його папку й підсвітити його;
        // папка у режимі файлу — відкрити її; нічого / не існує — найближча наявна папка вище, інакше корінь
        std::string p = this->dir;
        while (p.size() > 1 && p.back() == '/')
            p.pop_back();
        this->dir.clear();
        fs::Entry st;
        bool exact = true;
        while (!p.empty() && p != "/" && !fs::stat(p, st)) {
            p = fs::parent(p);
            exact = false;
        }
        if (!p.empty() && p != "/" && fs::stat(p, st)) {
            if (st.dir && !(folder && exact)) {
                this->dir = p;
            } else {
                initial = p;
                this->dir = fs::parent(p);
            }
        }
        if (this->dir == "/")
            this->dir.clear();
    }

protected:
    void onCreate() override {
        menu = std::make_unique<Menu>(screen());
        menu->setBack([this] {
            // На рівень вище; з кореня — скасувати
            if (dir.empty()) {
                close();
                return;
            }
            const std::string from = dir;
            bool root = false;
            for (const std::string& r : fs::roots())
                root = root || dir == r;
            dir = root ? "" : fs::parent(dir);
            post([this, from] {
                rebuild(from);
            });
        });
        rebuild(initial);
    }

    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    static constexpr const char* PREFS = "picker";
    static std::string memoryKey(const std::string& who) { // ключ до 15 символів — хеш (FNV-1a)
        uint32_t h = 2166136261u;
        for (unsigned char c : who)
            h = (h ^ c) * 16777619u;
        char buf[12];
        snprintf(buf, sizeof(buf), "d%08x", unsigned(h));
        return buf;
    }

    bool matches(const std::string& name) const {
        if (exts.empty())
            return true;
        const size_t dot = name.rfind('.');
        if (dot == std::string::npos)
            return false;
        const std::string e = lower(name.substr(dot + 1));
        return std::find(exts.begin(), exts.end(), e) != exts.end();
    }

    // from — звідки прийшли (вибрати цю папку в новому списку)
    void rebuild(const std::string& from) {
        menu->clear();
        menu->setTitle(dir.empty() ? title.c_str() : dir.c_str());
        int select = -1;
        if (dir.empty()) {
            for (const std::string& p : fs::roots()) {
                fs::Entry st;
                if (!fs::mounted(p.c_str()) || !fs::stat(p, st) || (!st.dir && (folder || !matches(p))))
                    continue;
                if (p == from)
                    select = menu->count();
                if (st.dir)
                    menu->add(LV_SYMBOL_DIRECTORY, (p.substr(1) + "/").c_str(), [this, p] { // "sd/", як у ls /
                        enter(p);
                    });
                else // примонтований файл
                    menu->add(FileManagerApp::typeIcon(p, false), p.substr(1).c_str(), [this, p] {
                        pick(p);
                    });
            }
        } else {
            if (folder)
                menu->add(LV_SYMBOL_OK, tr("Select"), [this] {
                    pick(dir);
                });
            std::vector<fs::Entry> entries;
            if (!fs::list(dir, entries))
                menu->add(LV_SYMBOL_WARNING, tr("Can't open"));
            for (const fs::Entry& e : entries) {
                const std::string p = fs::join(dir, e.name);
                if (e.dir) {
                    if (p == from)
                        select = menu->count();
                    menu->add(LV_SYMBOL_DIRECTORY, (e.name + "/").c_str(), [this, p] {
                        enter(p);
                    });
                } else if (!folder && matches(e.name)) {
                    if (p == from)
                        select = menu->count();
                    menu->add(FileManagerApp::typeIcon(e.name, false), (e.name + "\t" + fs::formatSize(e.size)).c_str(), [this, p] {
                        pick(p);
                    });
                }
            }
        }
        if (select >= 0)
            menu->select(select, false);
    }

    void enter(const std::string& p) {
        dir = p;
        post([this] {
            rebuild("");
        });
    }

    void pick(const std::string& p) {
        if (picked)
            return;
        picked = true;
        if (!key.empty() && users::prefString(PREFS, key.c_str()) != p)
            users::putPrefString(PREFS, key.c_str(), p);
        PickCallback f = cb;
        post([f, p] {
            if (f)
                f(p);
        });
        close();
    }

    std::string title, dir, initial, key;
    std::vector<std::string> exts;
    bool folder;
    PickCallback cb;
    bool picked = false;
    std::unique_ptr<Menu> menu;
};

} // namespace

App* makeFilePicker(std::string title, std::string startDir, std::vector<std::string> exts, bool folder, PickCallback cb,
                    const std::string& who) {
    return new FilePickerApp(std::move(title), std::move(startDir), std::move(exts), folder, std::move(cb), who);
}

void pickFile(std::string title, std::string startDir, std::vector<std::string> exts, PickCallback cb, const std::string& who) {
    AppManager::open(makeFilePicker(std::move(title), std::move(startDir), std::move(exts), false, std::move(cb), who));
}

void pickFolder(std::string title, std::string startDir, PickCallback cb, const std::string& who) {
    AppManager::open(makeFilePicker(std::move(title), std::move(startDir), {}, true, std::move(cb), who));
}

} // namespace ui
