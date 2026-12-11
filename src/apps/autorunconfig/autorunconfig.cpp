#include "autorunconfig.h"

#include <nilka.h>

#include "system/dialogs/ask.h"
#include "system/dialogs/filepicker.h"
#include "system/i18n.h"
#include "system/notify.h"
#include "system/ui.h"

namespace fs = nilka::fs;

void AutorunConfigApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(ui::tr("Autorun"));
    menu->setBack([this] {
        close();
    });
    rebuild();
}

void AutorunConfigApp::onShow() {
    if (shown++) // повернулись (вибір файлу, питання) — список міг змінитись
        rebuild();
}

bool AutorunConfigApp::onEvent(const nilka::Event& e) {
    if (e.action == nilka::Action::Menu) {
        askRemove(menu->selected());
        return true;
    }
    return menu->handle(e);
}

void AutorunConfigApp::rebuild() {
    const int sel = menu->selected();
    menu->clear();
    if (!fs::mounted(fs::HOME)) {
        menu->add(LV_SYMBOL_WARNING, ui::tr("/home is not mounted"));
        entries.clear();
        return;
    }
    entries = autorun::list();
    for (int i = 0; i < int(entries.size()); i++) {
        const autorun::Entry& e = entries[size_t(i)];
        // "clock.lua  працює"; посилання — ім'я цілі
        const std::string text = fs::basename(e.target) + "\t" + ui::tr(autorun::stateName(autorun::state(e.target)));
        menu->add(e.link ? LV_SYMBOL_LOOP : LV_SYMBOL_PLAY, text.c_str(), [this, i] {
            // Тап — що це (шлях), прибрати — довгим тапом
            ui::notify(entries[size_t(i)].link ? fs::basename(entries[size_t(i)].file) + " -> " + entries[size_t(i)].target
                                               : entries[size_t(i)].file);
        });
    }
    menu->add(LV_SYMBOL_PLUS, ui::tr("Add"), [this] {
        ui::pickFile(ui::tr("Script"), "", {"lua"}, [this](const std::string& p) {
            if (!autorun::add(p))
                ui::notify(ui::tr("Can't write"));
            rebuild(); // колбек — уже після повернення сюди (onShow був раніше)
        });
    });
    if (sel >= 0)
        menu->select(sel < menu->count() ? sel : menu->count() - 1, false);
}

void AutorunConfigApp::askRemove(int i) {
    if (i < 0 || i >= int(entries.size()))
        return;
    const autorun::Entry e = entries[size_t(i)];
    ui::ask(ui::tr("Remove from autorun?"), e.link ? fs::basename(e.target) : e.file, [this, e](bool yes) {
        if (yes)
            autorun::remove(e);
        rebuild();
    }, false);
}
