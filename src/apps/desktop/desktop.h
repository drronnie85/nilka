#pragma once
// Робочий стіл — корінь стеку застосунків (перший екран). Одним списком: Lua-віджети (картки), теки, ярлики і те, що є завжди, —
// Файли, Термінал, Параметри (останнім). «Нова папка» й «Додати віджет» — унизу меню будь-якого пункту (і «< Back» у теці).
// Усе — файли в ~/desktop (поки його немає — типовий /rom/share/desktop); ярлики пакетів pkg кладе туди ж. Ярлик на
// Lua з @type desklet — віджет (deskwidgets.h; файл чи ярлик, будь-де): тап — nilka.tap(). Порядок — ~/desktop/.order (довгий тап -> Перенести).
// Тап — відкрити ціль (як у файловому менеджері); довгий тап / Start — налаштувати, перенести, прибрати.
// Теки: справжня папка (не ярлик) у ~/desktop, будь-якої глибини (install.lua folder — тека для ярликів пакета).
// Тап відкриває її як окремий стіл (той самий DesktopApp зі шляхом): ярлики, віджети, теки, свій
// .order (у ~/desktop/ШЛЯХ; "---" — риска, "--- Текст" — підзаголовок), назва (.name) та іконка (.icon), без вбудованого. Пункт -> «У теку» (корінь стола, будь-яка або нова); тека -> те саме, Перейменувати,
// Прибрати (вміст — на рівень вище), Перенести. Ярлик на папку — теж тека стола; /rom/X доповнює /usr/X.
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

// Параметри — тека стола: пункти — рядки-desklet (rom/share/settings; пакети — /usr/share/settings, однакові теки — одна)
constexpr const char* SETTINGS_DIR = "/rom/share/settings";

class DesktopApp : public ui::App {
public:
    // Нові столи з тими самими теками, що відкриті зараз (корінь..верхній): після зміни теми (AppManager::rebuild); мова — onLanguage
    static std::vector<ui::App*> reopen();
    static std::string dir(); // "/home/nilka/desktop"; поки свого немає — типовий /rom/share/desktop (users::desktop)
    void makeOwn();

    // folder — шлях теки від ~/desktop ("Games/Shooters"), "" — корінь, або повний ("/rom/share/settings")
    explicit DesktopApp(std::string folder = "");
    ~DesktopApp() override;

protected:
    void onCreate() override;
    void onShow() override;
    void onHide() override;
    bool onEvent(const nilka::Event& e) override;
    bool onLanguage() override;

private:
    enum class Kind { Widget, Folder, Link, Separator }; // у звичайному порядку показу; Separator — лише з .order
    struct Item {
        Kind kind = Kind::Link;
        std::string file; // у папці робочого столу
        std::string key; // ціль ярлика з аргументами, сам файл або ключ вбудованого
        bool dir = false;
        bool pub = false; // не своє: з /rom чи /usr
        bool shared = false; // тека: є частина в /rom чи /usr
        std::string label; // як у меню
        std::string icon;
        std::string script; // Lua-застосунок або віджет
        std::string widget; // id віджета
        bool row = false; // віджет-рядок (без draw): пункт меню; slider — повзунок; hidden — visible() = false
        bool slider = false, hidden = false;
        bool rest = false; // немає в .order, стоїть на місці "*"
        int line = -1; // роздільник: номер рядка .order
        std::string target() const {
            return nilka::fs::isLink(file) ? nilka::fs::readLink(file) : file;
        }
    };
    std::vector<Item> collect() const;
    bool abs() const { // тека за повним шляхом (ярлик на теку: /rom/share/settings), не з ~/desktop
        return !folder.empty() && folder[0] == '/';
    }
    bool writableHere() const;
    std::string orderFile(bool write) const;
    std::string orderId(const Item& it) const;
    std::vector<std::string> readOrder() const; // рядки .order
    void rebuild(bool force = false); // без force — лише коли щось змінилось
    int indexOf(const std::string& widget) const;
    void updateRow(const std::string& widget); // стан рядка змінився (deskwidgets::known)
    void activate(int i);
    void itemMenu(int i);
    void moveItem(const std::string& key);
    void askRemove(const Item& it);
    void removeNow(const Item& it);
    std::string here() const; // своя папка, яку показуємо: ~/desktop або ~/desktop/ТЕКА (може ще не існувати)
    std::string usrHere() const; // друга половина: для /rom/X — /usr/X, інакше ""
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
    std::string startKey; // вибраний пункт на старті (reopen)
    uint32_t seen = 0; // users::desktopSerial()
    lv_timer_t* timer = nullptr;
    // Полегшена: сховані під іншим екраном пункти (10-15 КБ на теку) звільняємо, onShow будує знову
    void sleep();
    static ui::App* revive(ui::App* below);
    lv_timer_t* sleepTimer = nullptr;
    bool leaving = false; // стіл ховає відкритий з нього екран, а не меню пункту (воно тримається за items)
    bool asleep = false;
    int shown = 0;
    std::shared_ptr<deskwidgets::Host> host;
};
