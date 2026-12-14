#pragma once
// Settings -> Застосунки -> Сервіси (svc): усі сервіси — вбудовані (wifi, telnet...) і Lua — зі станом; тап — сторінка сервісу
// (запустити/зупинити, автозапуск, перезапуск, політика перезапуску, налаштування скрипта, прибрати);
// «Додати» — ui::pickFile (.lua) -> svc::add. Оновлюється таймером, коли змінюється стан.
#include <memory>
#include <string>
#include <vector>

#include "system/app.h"
#include "system/widgets/menu.h"

class ServicesApp : public ui::App {
public:
    ServicesApp() : App("services") {
    }

protected:
    void onCreate() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void rebuild();
    static std::string signature();
    static void onTimer(lv_timer_t* t);

    std::unique_ptr<ui::Menu> menu;
    lv_timer_t* timer = nullptr;
    std::string shown;
    std::vector<std::string> names; // пункт i -> сервіс
};

class ServiceApp : public ui::App {
public:
    explicit ServiceApp(std::string name) : App("service"), name(std::move(name)) {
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

    std::string name;
    std::unique_ptr<ui::Menu> menu;
    lv_timer_t* timer = nullptr;
    std::string shown;
};
