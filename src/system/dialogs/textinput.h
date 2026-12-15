#pragma once
// Введення тексту — окремий застосунок поверх поточного. Вигляд за формою екрана:
//   круглий     — кільце символів по краю. Енкодер вибирає символ (він великий у центрі),
//                 тап по центру — ввести його; тап по символу на кільці — ввести одразу.
//                 Кнопки: скасувати, стерти, сторінка (abc/ABC/123), OK. Свайп від верхнього краю — скасувати.
//   прямокутний — клавіатура-сітка. Стрілки — рух, A — натиснути, B — стерти (на порожньому — скасувати), ✕ — скасувати,
//                 Select — наступна сторінка, Start — OK. Тач теж працює.
//
//   ui::AppManager::open(new ui::TextInput("Password", "", true, [](const std::string& s) { ... }));
// onDone викликається лише після OK (тоді ж діалог закривається).
#include <functional>
#include <string>
#include <vector>

#include "system/app.h"

namespace ui {

class TextInput : public App {
public:
    using Done = std::function<void(const std::string&)>;

    TextInput(std::string title, std::string initial, bool masked, Done onDone);

protected:
    void onCreate() override;
    bool onEvent(const nilka::Event& e) override;

private:
    // спільне
    void type(const std::string& s);
    void backspace();
    void setPage(int page);
    void finish();
    void updateText();

    // круглий
    void createRound();
    void buildRing();
    void highlightRing(int index);
    void typeSelected();
    static void onRingClicked(lv_event_t* e);
    static void onCenterClicked(lv_event_t* e);
    static void onButtonClicked(lv_event_t* e);

    // прямокутний
    void createRect();
    void buildRows();
    void moveRect(int dRow, int dCol);
    void pressKey(uint32_t index);
    static void onMatrixEvent(lv_event_t* e);

    std::string titleText;
    std::string text;
    bool masked;
    bool reveal = false; // показати маскований текст (тап по полю)
    Done onDone;
    int page = 0;

    lv_obj_t* field = nullptr; // мітка з текстом
    lv_obj_t* pageBtnLbl = nullptr;

    // круглий
    std::vector<lv_obj_t*> ring;
    int ringSel = 0;
    lv_obj_t* bigChar = nullptr;

    // прямокутний
    lv_obj_t* matrix = nullptr;
    std::vector<std::vector<uint32_t>> rows; // індекси кнопок матриці по рядках
    int row = 0, col = 0;
};

} // namespace ui
