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
    MenuApp& separator(); // роздільник (займає індекс, як пункт; не вибирається)
    // Змінити текст пункту i (порядок add) — напр. значення налаштування після тапу
    void setText(int i, std::string text);
    void setIcon(int i, std::string icon);
    void remove(int i);
    void clear();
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
    bool onEvent(const nilka::Event& e) override;

private:
    static void openApp(App* app);

    struct Entry {
        std::string icon; // символ або шлях картинки (копія — можна тимчасовий рядок)
        std::string text;
        Menu::Callback cb;
        bool sep = false;
    };
    std::string title;
    bool back;
    std::vector<Entry> entries;
    std::unique_ptr<Menu> menu;
    std::function<void()> onShowCb;
    std::function<void(int)> onMenuCb;
};

} // namespace ui
