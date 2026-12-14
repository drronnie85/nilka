#pragma once
// Адаптивне меню: один API, вигляд за формою екрана.
//   круглий       — карусель: вибраний пункт великий у центрі, сусіди менші й бліді, індикатор позиції по краю;
//                   енкодер — плавна прокрутка, палець — тягнути вгору/вниз, тап по центру — відкрити,
//                   тап по сусіду — вибрати його
//   прямокутний   — вертикальний список з підсвіткою; стрілки, A — відкрити, тап — відкрити
//
// Використання в застосунку:
//   menu = std::make_unique<ui::Menu>(screen());
//   menu->setBack([this] { close(); });   // пункт «назад» першим (у кореневому меню — не треба)
//   menu->add(LV_SYMBOL_SETTINGS, "Settings", [] { ... });
//
// Значення пункту — після '\t' у тексті ("FPS\ton"): у списку — окремо, вирівняне праворуч; на круглому — "FPS: on".
// Індекси (add/select/selected/count/set*) — лише власні пункти; «назад» у них не входить (selected() == -1).
//   bool onEvent(const nilka::Event& e) override { return menu->handle(e); }
#include <lvgl.h>
#include <nilka.h>

#include <functional>
#include <string>
#include <vector>

namespace ui {

class Menu {
public:
    using Callback = std::function<void()>;

    explicit Menu(lv_obj_t* parent); // заповнює parent повністю (зазвичай App::screen())
    ~Menu();
    Menu(const Menu&) = delete;
    Menu& operator=(const Menu&) = delete;

    // Підкладки під пунктами круглого меню (є шпалери — світла картинка інакше «з'їдає» білий текст); усім меню
    static void setBackdrops(bool on);
    // Анімації (прокрутка каруселі/списку, бігучий текст); вимкнені — під Lua-шпалерами: кожна зміна екрана там дорога
    static void setAnimations(bool on);
    static bool animating(); // крутиться анімація каруселі (будь-якого меню)

    void setTitle(const char* title);
    void setBack(Callback onBack); // пункт «назад» на початку списку (круглий — стрілка в кружечку, прямокутний — «< Back»); вибір за замовчуванням — перший після нього
    // icon — символ LVGL (LV_SYMBOL_*) або шлях картинки ("/flash/lua/x/icon.png" — PNG/BMP/JPEG, зменшується під
    // висоту рядка, кеш); nullptr / "" — без іконки
    int add(const char* icon, const char* text, Callback onActivate = nullptr);
    // Роздільник (тонка риска): займає індекс, як пункт, але не вибирається — вибір його перескакує
    int addSeparator();
    void setText(int index, const char* text);
    void setIcon(int index, const char* icon); // nullptr — без іконки
    void setCallback(int index, Callback onActivate);
    void remove(int index);
    void clear(); // прибрати всі пункти
    void select(int index, bool animate = true);
    int selected() const {
        return sel - off();
    }
    int count() const {
        return int(items.size()) - off();
    }

    // Next/Prev/Activate з енкодера й кнопок. Тач обробляє саме меню (LVGL-події), жести тут ігноруються.
    bool handle(const nilka::Event& e);

private:
    struct Item {
        std::string text;
        std::string icon;
        Callback cb;
        lv_obj_t* obj;
        lv_obj_t* iconLbl;
        lv_obj_t* textLbl;
        lv_obj_t* valueLbl = nullptr; // прямокутний: значення праворуч
        lv_obj_t* iconImg = nullptr; // іконка-картинка (створюється, коли потрібна)
        bool sep = false; // роздільник (без міток)
        // Круглий: підкладка — окремий об'єкт під пунктом, розмір = пункт × масштаб (+ відступи). Не фон самого
        // пункту: масштабований пункт LVGL малює в ARGB-шар і перетворює попіксельно — з фоном шар більший і
        // непрозорий (прокрутка під шпалерами була вдвічі повільнішою)
        lv_obj_t* pill = nullptr;
        int16_t pillH = 0, pillV = 0; // відступи підкладки навколо пункту
    };

    // Внутрішні індекси (з урахуванням пункту «назад»)
    int off() const {
        return hasBack ? 1 : 0;
    }
    void selectAt(int index, bool animate = true, int dir = 0); // dir — куди перескакувати роздільник (0 — від sel)
    void activate(int index);
    lv_obj_t* createItem(Item& it);
    void createItemRound(Item& it);
    void createItemRect(Item& it);
    void refreshItem(Item& it);
    void styleBackdrop(Item& it); // круглий: пігулка під пунктом (або без неї)
    void setPill(Item& it, bool on, int16_t padH, int16_t padV);
    static void deleteItemObjs(Item& it);
    void updateMarquee(); // довгий текст прокручується лише на вибраному пункті // тексти, ширина міток (і точка масштабу на круглому)
    void layoutRound(); // розставити пункти каруселі за поточною позицією pos
    void highlightRect();
    void animateTo(int index);

    static void animExec(void* var, int32_t v);
    static void onRootEvent(lv_event_t* e);
    static void onItemClicked(lv_event_t* e);

    const bool round;
    std::vector<Item> items;
    int sel = 0;
    int marquee = -1; // пункт, чий текст зараз може прокручуватись
    bool hasBack = false;

    lv_obj_t* root = nullptr;
    lv_obj_t* title = nullptr;
    lv_obj_t* list = nullptr; // прямокутний: контейнер пунктів
    lv_obj_t* indicator = nullptr; // круглий: дуга позиції

    // Карусель: позиція у тисячних пункту (0 = перший у центрі)
    int32_t pos = 0;
    int32_t spacing = 0;
    int32_t dragStartPos = 0;
    int32_t dragAccum = 0;
    bool dragging = false;
    lv_point_t pressPt{0, 0}; // де палець торкнувся: зсув понад поріг — свайп (жест ОС), не тап
    static bool movedTooFar(const Menu* m);
};

} // namespace ui
