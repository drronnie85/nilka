#pragma once
// Застосунок-меню: заголовок + пункти (+ «назад»). Для розділів (Settings, About) і сторінок інформації
// (пункти без колбеку — просто рядки). Пункти додаються до відкриття:
//
//   auto* app = new ui::MenuApp("Settings");
//   app->add(LV_SYMBOL_WIFI, "WiFi", [] { ui::AppManager::open(new WiFiConfigApp()); });
//   ui::AppManager::open(app);
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "app.h"
#include "widgets/menu.h"

namespace ui {

class MenuApp : public App {
public:
    explicit MenuApp(std::string title, bool back = true);

    MenuApp& add(const char* icon, std::string text, Menu::Callback onActivate = nullptr);
    MenuApp& separator(const std::string& text = ""); // роздільник / підпис групи (займає індекс, не вибирається)
    // Повзунок (Menu::addSlider): значення змінюється прямо в меню, onChange — на кожну зміну
    MenuApp& slider(const char* icon, std::string text, const SliderSpec& spec, Menu::ChangeCallback onChange);
    void setSliderValue(int i, int value); // без onChange
    // Змінити текст пункту i (порядок add) — напр. значення налаштування після тапу
    void setText(int i, std::string text);
    void setIcon(int i, std::string icon);
    void setTitle(std::string text);
    void remove(int i);
    void clear();
    // Перенесення пункту i (Menu::startMove): енкодер / ↑↓ переставляють його; onMove(from, to) — уже переставлено
    void startMove(int i, Menu::MoveCallback onMove, Menu::Callback onEnd = nullptr);
    void select(int i);
    int selected() const; // -1 — «назад» або ще не відкрито
    // Застосунок став верхнім (відкрили / повернулись з іншого) — оновити значення
    void setOnShow(std::function<void()> cb) {
        onShowCb = std::move(cb);
    }
    // Menu-дія (довгий тап / Start) на пункті i; без колбека — не обробляється
    void setOnMenu(std::function<void(int)> cb) {
        onMenuCb = std::move(cb);
    }
    int count() const { // пунктів додано (індекс наступного add)
        return int(entries.size());
    }

    // Відкрити застосунок T (для колбеку пункту): add(icon, "WiFi", MenuApp::opener<WiFiConfigApp>())
    template <class T>
    static Menu::Callback opener() {
        return [] {
            openApp(new T());
        };
    }
    // Відкрити те, що поверне factory (напр. підменю — інший MenuApp): opener([] { return makeNetworkMenu(); })
    template <class F>
    static Menu::Callback opener(F factory) {
        return [factory] {
            openApp(factory());
        };
    }

protected:
    void onCreate() override;
    void onShow() override;
    bool onLanguage() override;
    bool onEvent(const nilka::Event& e) override;

private:
    static void openApp(App* app);

    struct Entry {
        std::string icon; // символ або шлях картинки (копія — можна тимчасовий рядок)
        std::string text;
        Menu::Callback cb;
        bool sep = false;
        bool slider = false;
        struct Slide {
            SliderSpec spec; // поточне значення тримаємо тут (переживає перебудову меню)
            Menu::ChangeCallback onChange;
        };
        std::shared_ptr<Slide> s; // лише у повзунка
        int id = 0; // повзунок: за ним колбек знаходить свій пункт (індекси зсуваються після remove)
    };
    void addToMenu(size_t i);
    int nextId = 1;
    std::string title;
    bool back;
    std::vector<Entry> entries;
    std::unique_ptr<Menu> menu;
    std::function<void()> onShowCb;
    std::function<void(int)> onMenuCb;
};

} // namespace ui
