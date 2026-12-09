#pragma once
// Довгий список — перевірка прокрутки ui::Menu.
#include <memory>

#include "system/app.h"
#include "system/widgets/menu.h"

class ListApp : public ui::App {
public:
    ListApp() : App("list") {
    }

protected:
    void onCreate() override;
    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    std::unique_ptr<ui::Menu> menu;
};
