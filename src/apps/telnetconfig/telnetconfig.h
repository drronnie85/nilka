#pragma once
// Налаштування telnet: увімкнути/вимкнути, пароль, стан (адреса / клієнт).
#include <memory>

#include "system/app.h"
#include "system/widgets/menu.h"

class TelnetConfigApp : public ui::App {
public:
    TelnetConfigApp() : App("telnet") {
    }

protected:
    void onCreate() override;
    void onShow() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    void refresh();

    std::unique_ptr<ui::Menu> menu;
    lv_timer_t* timer = nullptr;
};
