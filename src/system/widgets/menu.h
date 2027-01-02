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
// Енкодер на «назад»: стоїмо на ньому і швидко крутимо далі — BACK_TURNS кроків одним рухом — як тап. Решту руху ОС
// ковтає (ui::ignoreSpin). Розгін, що почався з іншого пункту і вперся в край, не закриває.
// Лише коли жести енкодера увімкнено (ui::spinGestures). Ривок (різко крутнути й зупинитись) = A / B — ще в nilka::input, для всіх.
//
// Значення пункту — після '\t' у тексті ("FPS\ton"): у списку — окремо, вирівняне праворуч; на круглому — "FPS: on".
// Пункт-повзунок (addSlider) — значення змінюється прямо в меню, без діалогу:
//   круглий      — тап / A по пункту вмикає правку: енкодер змінює значення, по краю — дуга-шкала (тягнеться пальцем),
//                  решта пунктів блякне; тап / A / Back — готово
//   прямокутний  — повзунок у рядку: ←→ змінюють значення вибраного пункту, A — правка (↑↓ теж змінюють, B/A — готово),
//                  тач — тягнути
// Перенесення (startMove): пункт підсвічений, решта блякне; енкодер / ↑↓ міняють його місцями з сусідом (роздільник —
// теж сусід: так пункт переходить в іншу групу), тап / A / Back — готово. Порядок даних застосунок міняє сам (onMove).
// Індекси (add/select/selected/count/set*) — лише власні пункти; «назад» у них не входить (selected() == -1).
//   bool onEvent(const nilka::Event& e) override { return menu->handle(e); }
#include <lvgl.h>
#include <nilka.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "scaledview.h"
#include "system/rcstr.h"

namespace ui {

class Title;

struct SliderSpec {
    int min = 0, max = 100, step = 1;
    int value = 0;
    std::string unit; // після числа ("%" — впритул, інше — через пробіл)
};

// Пунктів може бути сотні, а об'єкти LVGL (рядок з мітками — ~1,3 КБ, на круглому ще й маски) є лише в тих, що на екрані
// або поруч: їх створює й прибирає Menu::realize / layoutRound. Решта пункту — тексти (RcStr, спільні з MenuApp) і колбек.

// Вектор пунктів росте по 4, а не вдвічі: на платі без PSRAM зайва ємність — кілобайти
template <class V>
void growBy4(V& v) {
    if (NILKA_LITE && v.size() == v.capacity())
        v.reserve(v.size() + 4);
}

class Menu {
public:
    using Callback = std::function<void()>;
    using ChangeCallback = std::function<void(int value)>;
    using MoveCallback = std::function<void(int from, int to)>; // власні індекси; пункт уже переставлено

    explicit Menu(lv_obj_t* parent); // заповнює parent повністю (зазвичай App::screen())
    ~Menu();
    Menu(const Menu&) = delete;
    Menu& operator=(const Menu&) = delete;

    // Анімації (прокрутка каруселі/списку, бігучий текст); вимкнені — під Lua-шпалерами: кожна зміна екрана там дорога
    static void setAnimations(bool on);
    static bool animating(); // крутиться анімація каруселі (будь-якого меню)

    void setTitle(const char* title);
    void retranslate(); // мова змінилась: «назад»
    void setBack(Callback onBack); // пункт «назад» на початку списку («< Back»); вибір за замовчуванням — перший після нього
    // icon — символ LVGL (LV_SYMBOL_*) або шлях картинки ("/flash/lua/x/icon.png" — PNG/BMP/JPEG, зменшується під
    // висоту рядка, кеш); nullptr / "" — без іконки
    int add(const char* icon, const char* text, Callback onActivate = nullptr);
    int add(RcStr icon, RcStr text, std::shared_ptr<Callback> onActivate);
    // Пункти без свого колбека (списки: один обробник на всіх дешевший за колбек на кожен); index — власний
    void setOnActivate(ChangeCallback cb) {
        activateCb = std::move(cb);
    }
    // Роздільник: займає індекс, як пункт, але не вибирається — вибір його перескакує. Без тексту — тонка риска,
    // з текстом — підпис групи між двома рисками (сірий, менший шрифт)
    int addSeparator(const char* text = nullptr);
    // Картка w x h (віджет робочого столу): картинка ARGB8888 замість тексту; поки її немає — name. Вибір, тап і
    // перенесення — як у звичайного пункту
    int addCard(const char* name, int32_t w, int32_t h, Callback onActivate);
    void setCardImage(int index, const lv_draw_buf_t* buf); // той самий буфер із новим вмістом — теж викликати
    void setText(int index, const char* text) {
        setText(index, RcStr(text));
    }
    void setText(int index, RcStr text);
    void setIcon(int index, const char* icon) { // nullptr — без іконки
        setIcon(index, RcStr(icon));
    }
    void setIcon(int index, RcStr icon);
    void setCallback(int index, Callback onActivate);
    // Повзунок (див. угорі); onChange — на кожну зміну (перегляд наживо: яскравість, гучність)
    int addSlider(const char* icon, const char* text, const SliderSpec& spec, ChangeCallback onChange);
    void setSliderValue(int index, int value); // без onChange
    int sliderValue(int index) const;
    bool editing() const {
        return editIdx >= 0;
    }
    // Перенесення пункту index (див. угорі); onEnd — режим скінчився (тап / A / Back / clear)
    void startMove(int index, MoveCallback onMove, Callback onEnd = nullptr);
    void stopMove();
    bool moving() const {
        return moveIdx >= 0;
    }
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
    // Об'єкти LVGL пункту — лише поки він на екрані або поруч
    struct Row {
        lv_obj_t* obj = nullptr;
        lv_obj_t* iconLbl = nullptr;
        lv_obj_t* textLbl = nullptr;
        lv_obj_t* valueLbl = nullptr; // значення праворуч
        lv_obj_t* iconImg = nullptr;  // іконка-картинка (створюється, коли потрібна)
        lv_obj_t* bar = nullptr;      // прямокутний: lv_slider у рядку
        std::unique_ptr<ScaledView> view; // круглий: зменшена копія, поки пункт не в центрі
        std::string viewKey;              // вміст, з якого знято маски копії
        uint8_t tone = 0;                 // як пофарбований: звичайний / вибраний / переноситься (setTone)
    };
    struct Item {
        RcStr text;
        RcStr icon;
        std::shared_ptr<Callback> cb;
        struct Slide {
            std::string name; // текст без значення
            SliderSpec spec;
            ChangeCallback onChange;
        };
        std::shared_ptr<Slide> s; // лише у повзунка
        std::unique_ptr<Row> row;
        int16_t cardH = 0; // > 0 — картка: textLbl — назва, iconImg — картинка
        bool sep = false;  // роздільник (без міток)
    };

    // Внутрішні індекси (з урахуванням пункту «назад»)
    int off() const {
        return hasBack ? 1 : 0;
    }
    void selectAt(int index, bool animate = true, int dir = 0); // dir — куди перескакувати роздільник (0 — від sel)
    void activate(int index);
    int append(Item it, bool first); // спільне для add*: first — вибрати його
    bool firstOwn() const; // досі — лише «назад» і роздільники
    void createRow(Item& it);
    void dropRow(Item& it);
    void createRowRound(Item& it);
    void createRowRect(Item& it);
    void createSeparator(Item& it);
    void createValue(Item& it);
    // Прямокутний: y рядків рахуємо самі (не flex) — рядок без об'єктів місця в списку не має
    int32_t rowHeight(const Item& it) const;
    int rowAt(int32_t y) const; // -1 — нижче останнього
    void placeRows();
    void scrollToSelected();
    void realize(); // об'єкти рядкам біля видимої частини; у далеких — прибрати
    void styleRow(int index);
    bool realizing = false;
    int32_t plainH = 0;    // висота звичайного рядка
    lv_obj_t* tail = nullptr; // невидимий, під останнім рядком: межа прокрутки
    void refreshItem(Item& it);
    void updateMarquee(); // довгий текст прокручується лише на вибраному пункті // тексти, ширина міток (і точка масштабу на круглому)
    void layoutRound(); // розставити пункти каруселі за поточною позицією pos
    void highlightRect();
    // Вибраний пункт — однаково на обох екранах, за темою (theme::highlight): підкладка primary з контрастним текстом
    // або текст кольору primary; той, що переноситься, — так само, але secondary
    enum Tone : uint8_t { Normal, Selected, Moved };
    void setTone(int index, Tone t);
    void toneColors(Tone t, lv_color_t& text, lv_color_t& value) const;
    // Карусель: центри пунктів у px (риска тонка, підпис групи нижчий за пункт) і переведення pos <-> px
    int32_t halfHeight(const Item& it) const;
    void calcCenters();
    int32_t yOf(int32_t p) const;
    int32_t posOf(int32_t y) const;
    int itemAt(int32_t y) const;
    void layoutHighlight(int32_t y);
    void animateTo(int index);
    std::string sliderText(const Item& it) const;
    void setValueAt(int index, int value, bool notify); // повзунок: значення (з кроком і межами)
    void startEdit();
    void stopEdit();
    void updateGauge(); // круглий: дуга-шкала під значення пункту, що правиться

    static void animExec(void* var, int32_t v);
    static void onRootEvent(lv_event_t* e);
    static void onListClicked(lv_event_t* e);

    const bool round;
    std::vector<Item> items;
    int sel = 0;
    int marquee = -1; // пункт, чий текст зараз може прокручуватись
    bool hasBack = false;
    uint32_t turnedAt = nilka::os::millis(); // останнє обертання енкодера
    int spunFrom = -1; // вибраний перед притриманим кроком (Event::spin)
    uint32_t spunAt = 0;
    int backTurns = -1; // кроків далі за «назад» за цей рух; -1 — рух почався не з «назад»

    lv_obj_t* root = nullptr;
    std::unique_ptr<Title> title;
    lv_obj_t* list = nullptr; // прямокутний: контейнер пунктів
    lv_obj_t* indicator = nullptr; // круглий: дуга позиції
    lv_obj_t* gauge = nullptr; // круглий: дуга-шкала повзунка (поки правка)
    int editIdx = -1; // пункт-повзунок, що зараз правиться (внутрішній індекс)
    int moveIdx = -1; // пункт, що переноситься (внутрішній індекс)
    ChangeCallback activateCb;
    MoveCallback moveCb;
    Callback moveEndCb;
    void stepMove(int d);
    bool dimmed(int i) const { // правка повзунка: решта пунктів блякне
        return editIdx >= 0 && i != editIdx;
    }

    // Карусель: позиція у тисячних пункту (0 = перший у центрі)
    int32_t pos = 0;
    int32_t spacing = 0; // висота звичайного пункту
    std::vector<int32_t> centers;
    // Підкладка вибраного: стоїть у центрі, ширина — за пунктом. Окремий об'єкт, а не фон пункту: масштабований пункт LVGL
    // малює в ARGB-шар і перетворює попіксельно — з фоном шар більший і непрозорий (прокрутка була вдвічі повільнішою)
    lv_obj_t* hl = nullptr;
    int32_t dragStartY = 0;
    int32_t dragAccum = 0;
    bool dragging = false;
    lv_point_t pressPt{0, 0}; // де палець торкнувся: зсув понад поріг — свайп (жест ОС), не тап
    static bool movedTooFar(const Menu* m);
};

} // namespace ui
