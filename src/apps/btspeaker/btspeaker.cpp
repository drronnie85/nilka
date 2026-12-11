#include "btspeaker.h"

#include <string>

#include "system/dialogs/ask.h"
#include "system/ui.h"
#include "system/i18n.h"

namespace bt = nilka::btaudio;

void BtSpeakerApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle("Bluetooth");
    menu->setBack([this] {
        close();
    });
    rebuild();
    timer = lv_timer_create(onTimer, 300, this);
    if (bt::state() == bt::State::Idle && !bt::scanning())
        bt::scan(); // одразу шукаємо — найчастіше сюди заходять підключити нову колонку
}

void BtSpeakerApp::onDestroy() {
    lv_timer_delete(timer);
}

void BtSpeakerApp::onTimer(lv_timer_t* t) {
    auto* self = static_cast<BtSpeakerApp*>(lv_timer_get_user_data(t));
    if (bt::revision() != self->shownRev)
        self->rebuild();
}

void BtSpeakerApp::rebuild() {
    shownRev = bt::revision();
    devices = bt::devices();
    const bt::State st = bt::state();
    const std::string peer = bt::peer();
    const int sel = menu->count() ? menu->selected() : 0;
    menu->clear();

    if (!bt::available()) {
        menu->add(LV_SYMBOL_WARNING, ui::tr("No BT bridge firmware"));
        return;
    }
    // Стан поточної колонки і явна дія: відключитись (звук — у навушники) / підключитись знову
    const std::string status = peer.empty() ? std::string(ui::tr("No speaker")) : bt::peerName() + "\t" + ui::tr(bt::stateName(st));
    menu->add(st == bt::State::Streaming ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_BLUETOOTH, status.c_str());
    if (st != bt::State::Idle)
        menu->add(LV_SYMBOL_CLOSE, ui::tr("Disconnect"), [] {
            bt::disconnect();
        });
    else if (!peer.empty())
        menu->add(LV_SYMBOL_PLAY, ui::tr("Connect"), [] {
            bt::connectLast();
        });
    menu->add(LV_SYMBOL_REFRESH, ui::tr(bt::scanning() ? "Scanning..." : "Scan"), [] {
        bt::scan();
    });
    for (size_t i = 0; i < devices.size(); i++) {
        const bt::Device& d = devices[i];
        const std::string text = d.name == "?" ? d.addr : d.name;
        menu->add(d.addr == peer ? LV_SYMBOL_OK : LV_SYMBOL_AUDIO, text.c_str(), [this, i] {
            const bt::Device d = devices[i]; // копія: rebuild перезапише список
            ui::post([d] {
                bt::connect(d.addr, d.name == "?" ? "" : d.name);
            });
        });
    }
    if (!peer.empty())
        menu->add(LV_SYMBOL_TRASH, ui::tr("Forget speaker"), [name = bt::peerName()] {
            ui::ask(ui::tr("Forget speaker?"), name, [](bool yes) {
                if (yes)
                    bt::forget();
            }, false);
        });
    menu->select(sel < menu->count() ? sel : 0, false);
}
