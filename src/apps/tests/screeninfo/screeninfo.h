#pragma once
// Тест екрана й вводу: розмір, форма, безпечна зона (рамка), можливості, остання подія.
#include "system/app.h"

class ScreenInfoApp : public ui::App {
public:
    ScreenInfoApp() : App("screeninfo") {
    }

protected:
    void onCreate() override;
    bool onEvent(const nilka::Event& e) override;

private:
    lv_obj_t* eventLabel = nullptr;
};
