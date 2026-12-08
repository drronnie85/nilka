#pragma once
// Демо-застосунки для перевірки AppManager на обох формах екрана.
#include "system/app.h"

// Корінь: список кнопок, що відкривають інші застосунки (фокус — Rotate/стрілки, вибір — Tap/A)
class HomeApp : public ui::App {
public:
    HomeApp() : App("home") {}

protected:
    void onCreate() override;
};

// Дуга на весь екран: Next/Prev змінюють значення, дугу можна тягнути пальцем
class DialApp : public ui::App {
public:
    DialApp() : App("dial") {}

protected:
    void onCreate() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void setValue(int32_t v);
    lv_obj_t* arc = nullptr;
    lv_obj_t* label = nullptr;
    int32_t value = 50;
};

// Опис екрана: розмір, форма, безпечна зона (рамка), можливості, остання подія
class InfoApp : public ui::App {
public:
    InfoApp() : App("info") {}

protected:
    void onCreate() override;
    bool onEvent(const nilka::Event& e) override;

private:
    lv_obj_t* eventLabel = nullptr;
};
