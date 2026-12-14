#pragma once
// Лаунчер — корінь стеку застосунків: меню з усіх зареєстрованих застосунків.
#include <memory>

#include "system/app.h"
#include "system/widgets/menu.h"

class LauncherApp : public ui::App {
public:
    LauncherApp() : App("launcher") {
    }

protected:
    void onCreate() override;
    void onShow() override; // заголовок — хто на екрані (іконку могли змінити)
    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    std::unique_ptr<ui::Menu> menu;
};
