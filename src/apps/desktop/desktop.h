#pragma once
// Робочий стіл: спільний /home/public/desktop (ярлики пакетів — бачать усі) + свій ~/desktop (ярлики з деталей файлу:
// «На робочий стіл») — разом, за назвою. Прибрати спільне — адміністратору.
// Тап — відкрити ціль (як у файловому менеджері); Menu (довгий тап / Start) — прибрати з робочого столу.
#include <memory>
#include <string>
#include <vector>

#include "system/app.h"
#include "system/widgets/menu.h"

class DesktopApp : public ui::App {
public:
    static std::string dir(); // "/home/nilka/desktop" (users::dataDir)

    DesktopApp() : App("desktop") {
    }

protected:
    void onCreate() override;
    void onShow() override;
    bool onEvent(const nilka::Event& e) override;

private:
    struct Item {
        std::string file; // у ~/desktop
        std::string target; // ціль ярлика або сам файл
        bool dir;
        std::string label; // як у меню
        bool lua = false; // довгий тап — про застосунок / налаштування / прибрати
        bool pub = false; // зі спільного робочого столу
        std::string icon;
    };
    void rebuild();
    void askRemove(int i);
    void removeNow(int i);

    std::unique_ptr<ui::Menu> menu;
    std::vector<Item> items;
    int shown = 0;
};
