#include "wificonfig.h"

#include <ctype.h>
#include <stdio.h>

#include "services/network/network.h"
#include "system/dialogs/ask.h"
#include "system/appmanager.h"
#include "system/dialogs/textinput.h"
#include "system/ui.h"
#include "system/i18n.h"

namespace wifi = nilka::wifi;

namespace {

const lv_color_t COLOR_DIM = lv_color_hex(0x8A929C);
const lv_color_t COLOR_OK = lv_color_hex(0x4CAF50);
const lv_color_t COLOR_ERR = lv_color_hex(0xE53935);

bool isCurrent(const std::string& ssid) {
    return wifi::state() == wifi::State::Connected && wifi::ssid() == ssid;
}

// ---------------------------------------------------------------- підключення: спінер -> результат

class ConnectApp : public ui::App {
public:
    explicit ConnectApp(std::string ssid) : App("wifi-connect"), ssid(std::move(ssid)) {
    }

protected:
    void onCreate() override {
        lv_obj_t* c = content();
        lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(c, 12, 0);

        spinner = lv_spinner_create(c);
        lv_obj_set_size(spinner, 64, 64);

        icon = lv_label_create(c);
        lv_obj_set_style_text_font(icon, &lv_font_montserrat_48, 0);
        lv_obj_add_flag(icon, LV_OBJ_FLAG_HIDDEN);

        label = lv_label_create(c);
        lv_obj_set_width(label, lv_pct(100));
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        lv_label_set_text_fmt(label, ui::tr("Connecting to\n%s"), ssid.c_str());

        hint = lv_label_create(c);
        lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(hint, COLOR_DIM, 0);
        lv_label_set_text(hint, "");

        started = nilka::os::millis();
        timer = lv_timer_create(onTimer, 250, this);
    }

    void onDestroy() override {
        lv_timer_delete(timer);
    }

    bool onEvent(const nilka::Event& e) override {
        // Після результату — будь-яке «OK» закриває
        if (done && e.action == nilka::Action::Activate) {
            close();
            return true;
        }
        return false;
    }

private:
    static void onTimer(lv_timer_t* t) {
        auto* self = static_cast<ConnectApp*>(lv_timer_get_user_data(t));
        self->poll();
    }

    void poll() {
        if (done) {
            if (success && nilka::os::millis() - doneAt > 1500) {
                lv_timer_pause(timer);
                close();
            }
            return;
        }
        const wifi::State st = wifi::state();
        if (st == wifi::State::Connected && wifi::ssid() == ssid) {
            finish(true, LV_SYMBOL_OK, COLOR_OK, (ui::tr("Connected\n") + wifi::ip()).c_str());
        } else if (st == wifi::State::Disconnected || st == wifi::State::Off) {
            finish(false, LV_SYMBOL_CLOSE, COLOR_ERR, ui::tr(wifi::toString(wifi::lastError())));
        } else if (nilka::os::millis() - started > 20000) {
            network::disconnect();
            finish(false, LV_SYMBOL_CLOSE, COLOR_ERR, ui::tr("Timeout"));
        }
    }

    void finish(bool ok, const char* sym, lv_color_t color, const char* text) {
        done = true;
        success = ok;
        doneAt = nilka::os::millis();
        lv_obj_add_flag(spinner, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(icon, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(icon, sym);
        lv_obj_set_style_text_color(icon, color, 0);
        lv_label_set_text(label, text);
        if (!ok)
            lv_label_set_text(hint, ui::tr(display().has(nilka::CapKeys) ? "A / B - back" : "Tap - back"));
    }

    std::string ssid;
    lv_obj_t* spinner = nullptr;
    lv_obj_t* icon = nullptr;
    lv_obj_t* label = nullptr;
    lv_obj_t* hint = nullptr;
    lv_timer_t* timer = nullptr;
    uint32_t started = 0, doneAt = 0;
    bool done = false, success = false;
};

void openConnect(const std::string& ssid) {
    ui::AppManager::open(new ConnectApp(ssid));
}

// Підключитись: збережена/відкрита — одразу, інакше спершу пароль
void connectTo(const wifi::Network& n) {
    if (network::connectSaved(n.ssid)) {
        openConnect(n.ssid);
    } else if (!n.secure) {
        network::connect(n.ssid, "");
        openConnect(n.ssid);
    } else {
        const std::string ssid = n.ssid;
        ui::AppManager::open(new ui::TextInput(ui::tr("Password: ") + ssid, "", true, [ssid](const std::string& pass) {
            network::connect(ssid, pass);
            openConnect(ssid);
        }));
    }
}

// ---------------------------------------------------------------- деталі мережі

class DetailsApp : public ui::App {
public:
    explicit DetailsApp(wifi::Network n) : App("wifi-details"), net(std::move(n)) {
    }

protected:
    void onCreate() override {
        menu = std::make_unique<ui::Menu>(screen());
        menu->setTitle(net.ssid.c_str());
        menu->setBack([this] {
            close();
        });
        if (isCurrent(net.ssid)) {
            menu->add(LV_SYMBOL_CLOSE, ui::tr("Disconnect"), [this] {
                network::disconnect();
                ui::post([this] {
                    close();
                });
            });
        } else {
            menu->add(LV_SYMBOL_WIFI, ui::tr("Connect"), [this] {
                const wifi::Network n = net;
                ui::post([this, n] {
                    close();
                    connectTo(n);
                });
            });
        }
        if (network::isSaved(net.ssid)) {
            menu->add(LV_SYMBOL_TRASH, ui::tr("Forget"), [this] {
                const std::string ssid = net.ssid;
                ui::ask(ui::tr("Forget network?"), ssid, [this, ssid](bool yes) {
                    if (!yes)
                        return;
                    network::forget(ssid);
                    close();
                }, false);
            });
        }
        char buf[48];
        snprintf(buf, sizeof(buf), "%d dBm", net.rssi);
        menu->add(LV_SYMBOL_GPS, buf);
        snprintf(buf, sizeof(buf), ui::tr("Channel %u"), net.channel);
        menu->add(LV_SYMBOL_SETTINGS, buf);
        menu->add(net.secure ? LV_SYMBOL_EYE_CLOSE : LV_SYMBOL_EYE_OPEN, net.security);
        if (isCurrent(net.ssid))
            menu->add(LV_SYMBOL_HOME, wifi::ip().c_str());
    }

    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    wifi::Network net;
    std::unique_ptr<ui::Menu> menu;
};

} // namespace

// ---------------------------------------------------------------- список мереж

void WiFiConfigApp::onCreate() {
    network::holdAutoConnect(true); // не заважати скануванню
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle("WiFi");
    menu->setBack([this] {
        close();
    });
    rebuild();
    timer = lv_timer_create(onTimer, 300, this);
    if (network::enabled())
        startScan();
}

void WiFiConfigApp::onShow() {
    refresh();
}

void WiFiConfigApp::onDestroy() {
    lv_timer_delete(timer);
    network::holdAutoConnect(false);
}

bool WiFiConfigApp::onEvent(const nilka::Event& e) {
    if (e.action == nilka::Action::Menu) {
        const int i = menu->selected() - FIRST_NETWORK;
        if (i >= 0 && i < int(networks.size()))
            showDetails(i);
        return true;
    }
    return menu->handle(e);
}

void WiFiConfigApp::startScan() {
    if (wifi::startScan())
        scanning = true;
    refresh();
}

void WiFiConfigApp::rebuild() {
    // Зберігаємо вибір за SSID, бо порядок мереж міг змінитись
    std::string selSsid;
    const int s = menu->selected() - FIRST_NETWORK;
    if (s >= 0 && s < int(networks.size()))
        selSsid = networks[s].ssid;
    const int selOther = menu->selected();

    menu->clear();
    menu->add(LV_SYMBOL_POWER, "", [this] {
        network::setEnabled(!network::enabled());
        networks.clear();
        scanning = false;
        if (network::enabled())
            startScan();
        ui::post([this] {
            rebuild();
        }); // не видаляти пункти посеред обробки їхньої ж події
    });
    // Потужність передавача: по колу, чверті дБм (0 — як у ядра, ~20 дБм — максимум S3)
    menu->add(LV_SYMBOL_CHARGE, "", [this] {
        static const int POWERS[] = {0, 34, 44, 52, 60, 68, 78};
        const int n = int(sizeof(POWERS) / sizeof(POWERS[0]));
        int i = 0;
        while (i < n && POWERS[i] != network::txPower())
            i++;
        network::setTxPower(POWERS[(i + 1) % n]);
        refresh();
    });
    // Ім'я пристрою: <ім'я>.local у мережі; на кожному пристрої своє (за замовчуванням — з MAC)
    menu->add(LV_SYMBOL_HOME, "", [this] {
        ui::AppManager::open(new ui::TextInput(ui::tr("Name"), wifi::hostname(), false, [this](const std::string& v) {
            std::string h;
            for (char c : v) {
                c = char(tolower(uint8_t(c)));
                if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')
                    h += c;
            }
            if (h.size() > 31)
                h.resize(31);
            network::setHostname(h == wifi::defaultHostname() ? "" : h);
            refresh();
        }));
    });
    if (network::enabled()) {
        menu->add(LV_SYMBOL_REFRESH, "", [this] {
            startScan();
        });
        int newSel = selOther < FIRST_NETWORK ? selOther : 0;
        for (int i = 0; i < int(networks.size()); i++) {
            const int idx = menu->add(nullptr, networks[i].ssid.c_str(), [this, i] {
                activateNetwork(i);
            });
            if (!selSsid.empty() && networks[i].ssid == selSsid)
                newSel = idx;
        }
        menu->select(newSel, false);
    }
    refresh();
}

void WiFiConfigApp::refresh() {
    if (menu->count() == 0)
        return;
    const bool on = network::enabled();
    menu->setText(0, ui::trPair("WiFi", on ? "on" : "off").c_str());
    const int q = network::txPower();
    char p[24];
    snprintf(p, sizeof(p), "%.1f dBm", q / 4.0);
    menu->setText(1, (std::string(ui::tr("Power")) + "\t" + (q > 0 ? p : ui::tr("default"))).c_str());
    menu->setText(2, (std::string(ui::tr("Name")) + "\t" + wifi::hostname()).c_str());
    if (!on)
        return;
    menu->setText(3, ui::tr(scanning ? "Scanning..." : "Scan"));
    for (int i = 0; i < int(networks.size()) && FIRST_NETWORK + i < menu->count(); i++) {
        const wifi::Network& n = networks[i];
        const char* icon = isCurrent(n.ssid) ? LV_SYMBOL_OK : network::isSaved(n.ssid) ? LV_SYMBOL_SAVE : n.secure ? LV_SYMBOL_WIFI : LV_SYMBOL_EYE_OPEN;
        menu->setIcon(FIRST_NETWORK + i, icon);
    }
}

void WiFiConfigApp::activateNetwork(int i) {
    if (i < 0 || i >= int(networks.size()))
        return;
    if (isCurrent(networks[i].ssid))
        showDetails(i);
    else
        connectTo(networks[i]);
}

void WiFiConfigApp::showDetails(int i) {
    ui::AppManager::open(new DetailsApp(networks[i]));
}

void WiFiConfigApp::onTimer(lv_timer_t* t) {
    auto* self = static_cast<WiFiConfigApp*>(lv_timer_get_user_data(t));
    if (!self->scanning)
        return;
    std::vector<wifi::Network> found;
    const int n = wifi::scanResult(found);
    if (n == -1)
        return; // ще сканує
    self->scanning = false;
    if (n >= 0)
        self->networks = std::move(found);
    self->rebuild();
}
