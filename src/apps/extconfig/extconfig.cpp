#include "extconfig.h"

#include <nilka.h>

#include "system/dialogs/ask.h"
#include "system/i18n.h"
#include "system/ui.h"

namespace ext = nilka::ext;

void ExtConfigApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(ui::tr("Extension"));
    menu->setBack([this] {
        close();
    });
    rebuild();
    timer = lv_timer_create(onTimer, 300, this);
}

void ExtConfigApp::onDestroy() {
    lv_timer_delete(timer);
}

void ExtConfigApp::onTimer(lv_timer_t* t) {
    auto* self = static_cast<ExtConfigApp*>(lv_timer_get_user_data(t));
    if (self->signature() != self->shown)
        self->rebuild();
}

std::string ExtConfigApp::signature() const {
    return std::to_string(int(ext::source())) + std::to_string(ext::enabled()) + std::to_string(int(ext::state())) +
           ext::pairedMac();
}

void ExtConfigApp::rebuild() {
    shown = signature();
    const int sel = menu->count() ? menu->selected() : 0;
    menu->clear();
    const bool local = ext::source() == ext::Source::Local;

    if (ext::hasLocal())
        menu->add(LV_SYMBOL_SHUFFLE, ui::trPair("Pins", ui::tr(local ? "Board" : "Module")).c_str(), [local] {
            ext::setSource(local ? ext::Source::Module : ext::Source::Local);
        });

    if (local) {
        ext::Info i;
        if (ext::info(i)) {
            std::string names;
            for (const auto& p : i.pins)
                names += (names.empty() ? "" : " ") + p.name;
            menu->add(LV_SYMBOL_LIST, names.c_str());
        }
        menu->select(sel < menu->count() ? sel : 0, false);
        return;
    }

    const ext::State st = ext::state();
    if (st == ext::State::Pairing) {
        menu->add(LV_SYMBOL_REFRESH, ui::tr("Pairing: hold BOOT on the module"));
        menu->add(LV_SYMBOL_CLOSE, ui::tr("Cancel"), [] {
            ext::stopPairing();
        });
        menu->select(sel < menu->count() ? sel : 0, false);
        return;
    }

    if (ext::paired()) {
        menu->add(LV_SYMBOL_POWER, ui::trPair("Module", ui::tr(ext::enabled() ? "on" : "off")).c_str(), [] {
            ext::setEnabled(!ext::enabled());
        });
        const char* state = st == ext::State::Connected ? "Connected" : st == ext::State::Searching ? "Searching..." : "Off";
        menu->add(st == ext::State::Connected ? LV_SYMBOL_OK : LV_SYMBOL_WIFI, ui::trPair("State", ui::tr(state)).c_str());
        ext::Info i;
        if (st == ext::State::Connected && ext::info(i))
            menu->add(LV_SYMBOL_USB, (i.chip + "\t" + std::to_string(i.pins.size()) + " " + ui::tr("pins")).c_str());
        menu->add(nullptr, ext::pairedMac().c_str());
    }
    menu->add(LV_SYMBOL_PLUS, ui::tr(ext::paired() ? "Pair another module" : "Pair module"), [] {
        ext::startPairing();
    });
    if (ext::paired())
        menu->add(LV_SYMBOL_TRASH, ui::tr("Forget module"), [] {
            ui::ask(ui::tr("Forget module?"), ext::pairedMac(), [](bool yes) {
                if (yes)
                    ext::forget();
            }, false);
        });
    menu->select(sel < menu->count() ? sel : 0, false);
}
