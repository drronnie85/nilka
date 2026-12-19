#pragma once
// Робочий стіл — корінь стеку застосунків (перший екран). Одним списком: Lua-віджети (картки), ярлики і те, що є завжди, —
// Файли, Термінал, Параметри, Віджети.
// Усе, крім вбудованого, — файли: спільний /home/public/desktop (ярлики пакетів — бачать усі) + свій ~/desktop. Ярлик на
// .../share/widgets/NAME.lua — віджет (deskwidgets.h): тап — nilka.tap(). Порядок — ~/desktop/.order (довгий тап -> Перенести).
// Тап — відкрити ціль (як у файловому менеджері); довгий тап / Start — налаштувати, перенести, прибрати (спільне — адміністратору).
#include <memory>
#include <string>
#include <vector>

#include "deskwidgets.h"
#include "system/app.h"
#include "system/widgets/menu.h"

class DesktopApp : public ui::App {
public:
    static std::string dir(); // "/home/nilka/desktop" (users::dataDir)

    DesktopApp() : App("desktop") {
    }
    ~DesktopApp() override;

protected:
    void onCreate() override;
    void onShow() override;
    void onHide() override;
    bool onEvent(const nilka::Event& e) override;

private:
    enum class Kind { Widget, Link, Builtin }; // у звичайному порядку показу
    struct Item {
        Kind kind = Kind::Link;
        std::string file; // у папці робочого столу
        std::string key; // ціль ярлика з аргументами, сам файл або ключ вбудованого
        bool dir = false;
        bool pub = false; // зі спільного робочого столу
        std::string label; // як у меню
        std::string icon;
        std::string script; // Lua-застосунок або віджет
        std::string widget; // id віджета
        int builtin = -1;
        std::string target() const {
            return nilka::fs::isLink(file) ? nilka::fs::readLink(file) : file;
        }
    };
    std::vector<Item> collect() const;
    void rebuild(bool force = false); // без force — лише коли щось змінилось
    int indexOf(const std::string& widget) const;
    void activate(int i);
    void itemMenu(int i);
    void moveItem(const std::string& key);
    void askRemove(const Item& it);
    void removeNow(const Item& it);

    std::unique_ptr<ui::Menu> menu;
    std::vector<Item> items;
    std::string signature;
    uint32_t seen = 0; // users::desktopSerial()
    lv_timer_t* timer = nullptr;
    int shown = 0;
    std::shared_ptr<deskwidgets::Host> host;
};
