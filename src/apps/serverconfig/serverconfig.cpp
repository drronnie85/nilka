#include "serverconfig.h"

#include <nilka.h>
#include <string.h>

#include "services/ftp/ftp.h"
#include "services/telnet/telnet.h"
#include "services/web/web.h"
#include "system/appmanager.h"
#include "system/i18n.h"

namespace {
enum { ITEM_TOGGLE, ITEM_STATUS };

// Стан сервісу англійською ("Off", "Waiting for WiFi", "Client 1.2.3.4", адреса) -> мовою інтерфейсу
std::string statusText(const std::string& s) {
    for (const char* prefix : {"Clients: ", "Client ", "Updating "}) // "Client 1.2.3.4", "Updating 42%"
        if (s.compare(0, strlen(prefix), prefix) == 0)
            return ui::tr(prefix) + s.substr(strlen(prefix));
    return ui::tr(s);
}
} // namespace

ServerConfigApp* ServerConfigApp::forWeb() {
    return new ServerConfigApp({"Web (OTA)", ::web::enabled, ::web::setEnabled, ::web::status});
}

ServerConfigApp* ServerConfigApp::forTelnet() {
    return new ServerConfigApp({"Telnet", ::telnet::enabled, ::telnet::setEnabled, ::telnet::status});
}

ServerConfigApp* ServerConfigApp::forFtp() {
    return new ServerConfigApp({"FTP", ::ftp::enabled, ::ftp::setEnabled, ::ftp::status});
}

void ServerConfigApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(srv.title);
    menu->setBack([this] {
        close();
    });
    menu->add(LV_SYMBOL_POWER, "", [this] {
        srv.setEnabled(!srv.enabled());
        refresh();
    });
    refresh(); // пункт стану (адреса / клієнт) — лише коли сервер увімкнено
    timer = lv_timer_create(
        [](lv_timer_t* t) {
            static_cast<ServerConfigApp*>(lv_timer_get_user_data(t))->refresh();
        },
        1000,
        this
    );
}

bool ServerConfigApp::onEvent(const nilka::Event& e) {
    return menu->handle(e);
}

void ServerConfigApp::onShow() {
    if (menu)
        refresh();
}

void ServerConfigApp::onDestroy() {
    lv_timer_delete(timer);
}

void ServerConfigApp::refresh() {
    const bool on = srv.enabled();
    menu->setText(ITEM_TOGGLE, ui::trPair(srv.title, on ? "on" : "off").c_str());
    if (on && menu->count() <= ITEM_STATUS)
        menu->add(LV_SYMBOL_WIFI, "");
    else if (!on && menu->count() > ITEM_STATUS)
        menu->remove(ITEM_STATUS);
    if (on)
        menu->setText(ITEM_STATUS, statusText(srv.status()).c_str());
}
