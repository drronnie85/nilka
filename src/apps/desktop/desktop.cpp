#include "desktop.h"

#include <nilka.h>

#include "apps/filemanager/filemanager.h"
#include "system/appmanager.h"
#include "system/dialogs/ask.h"
#include "system/i18n.h"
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
        askRemove(menu->selected());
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
        if (it.dir)
            label += "/";
        items.push_back(it);
        const int i = int(items.size()) - 1;
        menu->add(FileManagerApp::iconOf(it.target, it.dir), label.c_str(), [this, i] {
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
