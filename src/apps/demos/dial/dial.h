#pragma once
// Дуга на весь екран: Next/Prev змінюють значення, дугу можна тягнути пальцем.
#include "system/app.h"

class DialApp : public ui::App {
public:
    DialApp() : App("dial") {
        setFullscreen(true);
    }

protected:
    void onCreate() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void setValue(int32_t v);
    lv_obj_t* arc = nullptr;
    lv_obj_t* label = nullptr;
    int32_t value = 50;
};
