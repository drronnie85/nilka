#pragma once
// Settings -> Sound: гучність (тап — +10%, після 100 — 0; пискне новою гучністю), вібро на ввід (вкл/викл),
// тест.
#include <memory>

#include "system/app.h"
#include "system/widgets/menu.h"

class SoundConfigApp : public ui::App {
public:
    SoundConfigApp() : App("sound") {
    }

protected:
    void onCreate() override;
    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    void refresh();

    std::unique_ptr<ui::Menu> menu;
    int volumeItem = -1, vibroItem = -1;
};
