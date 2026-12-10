#include "telnetconfig.h"

#include "services/telnet/telnet.h"
#include "system/appmanager.h"
#include "system/dialogs/textinput.h"

namespace {
enum { ITEM_TOGGLE, ITEM_PASSWORD, ITEM_STATUS };
} // namespace

void TelnetConfigApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle("Telnet");
    menu->setBack([this] {
        close();
    });
    menu->add(LV_SYMBOL_POWER, "", [this] {
        telnet::setEnabled(!telnet::enabled());
        refresh();
    });
    menu->add(LV_SYMBOL_EYE_CLOSE, "", [] {
        // Порожній пароль — вхід без пароля
        ui::AppManager::open(new ui::TextInput("Telnet password", "", true, [](const std::string& p) {
            telnet::setPassword(p);
        }));
    });
    refresh(); // пункт стану (адреса / клієнт) — лише коли telnet увімкнено
    timer = lv_timer_create(
        [](lv_timer_t* t) {
            static_cast<TelnetConfigApp*>(lv_timer_get_user_data(t))->refresh();
        },
        1000,
        this
    );
}

void TelnetConfigApp::onShow() {
    if (menu)
        refresh();
}

void TelnetConfigApp::onDestroy() {
    lv_timer_delete(timer);
}

void TelnetConfigApp::refresh() {
    const bool on = telnet::enabled();
    menu->setText(ITEM_TOGGLE, on ? "Telnet\ton" : "Telnet\toff");
    menu->setText(ITEM_PASSWORD, telnet::hasPassword() ? "Password\tset" : "Password\tnone");
    if (on && menu->count() <= ITEM_STATUS)
        menu->add(LV_SYMBOL_WIFI, "");
    else if (!on && menu->count() > ITEM_STATUS)
        menu->remove(ITEM_STATUS);
    if (on)
        menu->setText(ITEM_STATUS, telnet::status().c_str());
}
