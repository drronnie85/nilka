#pragma once
// Налаштування статусбару: для кожного віджета — режим (немає / значок / значення; годинник — з секундами).
// Місця віджетів фіксовані. Тап по пункту — наступний режим; зміни застосовуються й зберігаються одразу.
#include <memory>

#include "system/app.h"
#include "system/widgets/menu.h"

class StatusBarConfigApp : public ui::App {
public:
    StatusBarConfigApp() : App("statusbar") {
    }

protected:
    void onCreate() override;
    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    void refresh();

    std::unique_ptr<ui::Menu> menu;
};
