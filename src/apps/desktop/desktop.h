#pragma once
// Робочий стіл — корінь стеку застосунків (перший екран). Одним списком: Lua-віджети (картки), теки, ярлики і те, що є завжди, —
// Файли, Термінал, Параметри (останнім). «Нова папка» й «Додати віджет» — унизу меню будь-якого пункту (і «< Back» у теці).
// Усе, крім вбудованого, — файли: спільний /home/public/desktop (ярлики пакетів — бачать усі) + свій ~/desktop. Ярлик на
// .../share/widgets/NAME.lua — віджет (deskwidgets.h): тап — nilka.tap(). Порядок — ~/desktop/.order (довгий тап -> Перенести).
// Тап — відкрити ціль (як у файловому менеджері); довгий тап / Start — налаштувати, перенести, прибрати (спільне — адміністратору).
// Теки: справжня папка (не ярлик) у ~/desktop або /home/public/desktop (туди pkg кладе ярлики, install.lua folder), будь-якої
// глибини; однаковий шлях — одна тека. Тап відкриває її як окремий стіл (той самий DesktopApp зі шляхом): ярлики, віджети, теки, свій
// .order (у ~/desktop/ШЛЯХ), без вбудованого. Пункт -> «У теку» (будь-яка або нова) / «На робочий стіл»; тека -> те саме, Перейменувати,
// Прибрати (вміст — на рівень вище) — лише своя, без спільної частини; Перенести — будь-яка. Спільний ярлик не переноситься:
// у теку чи на стіл — свій ярлик на ту ж ціль, а спільний з таким ключем ховається скрізь. Ярлик на папку — Файли.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "deskwidgets.h"
#include "system/app.h"
#include "system/widgets/menu.h"

namespace ui {
class MenuApp;
}

class DesktopApp : public ui::App {
public:
    static std::string dir(); // "/home/nilka/desktop" (users::dataDir)

    explicit DesktopApp(std::string folder = "") : App("desktop"), folder(std::move(folder)) { // folder — шлях теки
    }
    ~DesktopApp() override;

protected:
    void onCreate() override;
    void onShow() override;
    void onHide() override;
    bool onEvent(const nilka::Event& e) override;

private:
    enum class Kind { Widget, Folder, Link, Builtin }; // у звичайному порядку показу
    struct Item {
        Kind kind = Kind::Link;
        std::string file; // у папці робочого столу
        std::string key; // ціль ярлика з аргументами, сам файл або ключ вбудованого
        bool dir = false;
        bool pub = false; // зі спільного робочого столу (тека: лише спільна)
        bool shared = false; // тека: є спільна частина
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
    std::string here() const; // своя папка, яку показуємо: ~/desktop або ~/desktop/ТЕКА (може ще не існувати)
    std::string pubHere() const; // спільна: /home/public/desktop[/ТЕКА]
    std::string title() const;
    void toFolder(const Item& it); // вибрати теку (або нову) і перенести туди
    void moveInto(const Item& it, const std::string& folderTo); // folderTo — шлях теки від кореня, "" — стіл
    void addHereItems(ui::MenuApp* a); // Нова тека, Додати віджет — у цю теку
    void newFolder(std::function<void(const std::string&)> done = nullptr); // нова тека тут; done(шлях) — замість показу
    void addWidget();
    void saveOrder();
    void renameFolder(const Item& it);
    void removeFolder(const Item& it);

    const std::string folder; // шлях теки від кореня стола ("Games/Shooters"), "" — корінь

    std::unique_ptr<ui::Menu> menu;
    std::vector<Item> items;
    std::string signature;
    uint32_t seen = 0; // users::desktopSerial()
    lv_timer_t* timer = nullptr;
    int shown = 0;
    std::shared_ptr<deskwidgets::Host> host;
};
