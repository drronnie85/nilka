#include "serverconfig.h"

#include <nilka.h>
#include <string.h>

#include "services/ftp/ftp.h"
#include "services/telnet/telnet.h"
#include "services/web/web.h"
#include "system/appmanager.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/textinput.h"
#include "system/i18n.h"

namespace {
enum { ITEM_TOGGLE, ITEM_PASSWORD, ITEM_STATUS };

// Простий пароль (як у Keira): 6 символів без схожих (0/o, 1/l/i), його видно в пункті
std::string generatePassword() {
    static const char ABC[] = "abcdefghjkmnpqrstuvwxyz23456789";
    uint8_t r[6];
    nilka::crypto::random(r, sizeof(r));
    std::string p;
    for (uint8_t b : r)
        p += ABC[b % (sizeof(ABC) - 1)];
    return p;
}

// Стан сервісу англійською ("Off", "Waiting for WiFi", "Client 1.2.3.4", адреса) -> мовою інтерфейсу
std::string statusText(const std::string& s) {
    for (const char* prefix : {"Clients: ", "Client ", "Updating "}) // "Client 1.2.3.4", "Updating 42%"
        if (s.compare(0, strlen(prefix), prefix) == 0)
            return ui::tr(prefix) + s.substr(strlen(prefix));
    return ui::tr(s);
}
} // namespace

ServerConfigApp* ServerConfigApp::forWeb() {
    return new ServerConfigApp({"Web (OTA)", ::web::enabled, ::web::setEnabled, ::web::hasPassword, ::web::password, ::web::setPassword, ::web::status});
}

ServerConfigApp* ServerConfigApp::forTelnet() {
    return new ServerConfigApp(
        {"Telnet", ::telnet::enabled, ::telnet::setEnabled, ::telnet::hasPassword, ::telnet::password, ::telnet::setPassword, ::telnet::status}
    );
}

ServerConfigApp* ServerConfigApp::forFtp() {
    return new ServerConfigApp({"FTP", ::ftp::enabled, ::ftp::setEnabled, ::ftp::hasPassword, ::ftp::password, ::ftp::setPassword, ::ftp::status});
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
    menu->add(LV_SYMBOL_EYE_CLOSE, "", [this] {
        // Порожній пароль — вхід без пароля
        auto set = srv.setPassword;
        ui::AppManager::open(new ui::TextInput(std::string(srv.title) + ": " + ui::tr("Password"), srv.password(), false, [set](const std::string& p) {
            set(p);
        }));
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
    if (e.action == nilka::Action::Menu) {
        if (menu->selected() == ITEM_PASSWORD) {
            auto set = srv.setPassword;
            ui::ask(ui::tr("Generate new password?"), "", [set](bool yes) {
                if (yes)
                    set(generatePassword()); // пункт оновить onShow
            });
        }
        return true;
    }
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
    const std::string pw = srv.password();
    menu->setText(ITEM_PASSWORD, (std::string(ui::tr("Password")) + "\t" + (pw.empty() ? ui::tr("none") : pw)).c_str());
    if (on && menu->count() <= ITEM_STATUS)
        menu->add(LV_SYMBOL_WIFI, "");
    else if (!on && menu->count() > ITEM_STATUS)
        menu->remove(ITEM_STATUS);
    if (on)
        menu->setText(ITEM_STATUS, statusText(srv.status()).c_str());
}
