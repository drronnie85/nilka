#pragma once
// Введення тексту — окремий застосунок поверх поточного. Вигляд за формою екрана:
//   круглий     — кільце символів по краю. Енкодер вибирає символ (він великий у центрі),
//                 тап по центру — ввести його; тап по символу на кільці — ввести одразу.
//                 Обабіч великого символу: ✕ ліворуч, OK праворуч. Нижній ряд: ⇧ (лише на сторінці літер),
//                 сторінка (абв/123/#+=), розкладка, стерти. Свайп від верхнього краю — скасувати.
//   прямокутний — клавіатура-сітка. Стрілки — рух, A — натиснути, B — стерти (на порожньому — скасувати), ✕ — скасувати,
//                 Select — наступна сторінка, Start — OK. ⇧ — у нижньому ряду сторінки літер. Тач теж працює.
// Регістр — окрема кнопка ⇧: тап — велика на одну літеру, ще тап — Caps (⇧⇧), ще — малі.
// Режим Text: порожнє поле — ⇧ сам (з великої літери). Plain (логіни, імена файлів, команди) і Password — без цього.
// Розкладки — system/keyboard.h; кнопка з короткою назвою поточної («eng», «укр») перемикає по колу (одна — кнопки немає).
// Починає з останньої вживаної, паролі (masked) — з en.
//
// Фізична клавіатура: друк, Backspace, Enter — OK, Esc — скасувати; екранна тоді ховається (дотик, енкодер чи кнопка — знову видно).
//
//   ui::AppManager::open(new ui::TextInput("Password", "", ui::TextInput::Password, [](const std::string& s) { ... }));
// onDone викликається лише після OK (тоді ж діалог закривається).
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "system/app.h"
#include "system/keyboard.h"
#include "system/widgets/title.h"

namespace ui {

class TextInput : public App {
public:
    using Done = std::function<void(const std::string&)>;
    enum Mode : uint8_t { Text, Plain, Password };

    TextInput(std::string title, std::string initial, Mode mode, Done onDone);

protected:
    void onCreate() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override;
    bool spinGestures() const override { // енкодер біжить по символах: ривок не мусить ставати A/B
        return false;
    }

private:
    // спільне
    void type(const std::string& s);
    void backspace();
    void setPage(int page);
    void nextLayout();
    const keyboard::Layout& layout() const {
        return layouts[layoutIdx];
    }
    std::string pageName(int page) const; // "abc", "ABC" — перші літери розкладки
    void finish();
    bool onKeyboard(const nilka::Event& e); // фізична клавіатура
    void showKeys(bool on); // екранна клавіатура: сховати, поки друкують на фізичній
    void updateText();
    void toggleCase(); // ⇧: малі -> одна велика -> Caps -> малі
    void setCase(uint8_t c);
    void autoCase(); // Text і порожньо — одна велика
    bool upper() const {
        return casing != Lower;
    }

    // круглий
    void createRound();
    void buildRing(int sel = 0);
    void highlightRing(int index);
    void typeSelected();
    static void onRingClicked(lv_event_t* e);
    static void onCenterClicked(lv_event_t* e);
    static void onButtonClicked(lv_event_t* e);

    // прямокутний
    void createRect();
    void buildMatrix();
    void moveRect(int dRow, int dCol);
    void pressKey(uint32_t index);
    static void onMatrixEvent(lv_event_t* e);

    std::string titleText;
    std::string text;
    Mode mode;
    bool masked;
    enum : uint8_t { Lower, Shift, Caps };
    uint8_t casing = Lower;
    bool reveal = false; // показати маскований текст (тап по полю)
    Done onDone;
    int page = 0;
    std::vector<keyboard::Layout> layouts; // увімкнені
    size_t layoutIdx = 0;
    bool keysShown = true;
    std::string prevLayout; // masked починає з en — повернути

    std::unique_ptr<Title> titleW; // ui::Title: круглий — дугою вгорі, прямокутний — смужка
    lv_obj_t* field = nullptr; // мітка з текстом
    lv_obj_t* pageBtnLbl = nullptr;
    lv_obj_t* layoutBtnLbl = nullptr;
    lv_obj_t* shiftBtn = nullptr; // круглий

    // круглий
    std::vector<lv_obj_t*> ring;
    keyboard::Chars ringChars;
    int ringSel = 0;
    lv_obj_t* bigChar = nullptr;

    // прямокутний
    enum class Act : uint8_t { Type, Cancel, Page, Layout, Erase, Ok, Shift };
    struct KeyAct {
        Act act;
        int page;
    };
    lv_obj_t* matrix = nullptr;
    std::vector<std::string> labels; // тексти кнопок і вказівники на них: LVGL тримає мапу весь час
    std::vector<const char*> map;
    std::vector<KeyAct> acts; // за індексом кнопки
    std::vector<std::vector<uint32_t>> rows; // індекси кнопок матриці по рядках
    int row = 0, col = 0;
};

} // namespace ui
