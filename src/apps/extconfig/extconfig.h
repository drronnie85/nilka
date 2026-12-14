#pragma once
// Settings -> Пристрої -> Розширення: модуль extbridge (увімк./вимк., стан, сполучення, забути), на Лілці — джерело пінів
// (свої / модуль). Оновлюється таймером, коли змінюється стан nilka::ext.
#include <memory>
#include <string>

#include "system/app.h"
#include "system/widgets/menu.h"

class ExtConfigApp : public ui::App {
public:
    ExtConfigApp() : App("extconfig") {
    }

protected:
    void onCreate() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    void rebuild();
    std::string signature() const;
    static void onTimer(lv_timer_t* t);

    std::unique_ptr<ui::Menu> menu;
    lv_timer_t* timer = nullptr;
    std::string shown;
};
