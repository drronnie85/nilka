#pragma once
// «Термінал» — оболонка прямо на екрані: shell::Terminal (той самий, що в telnet / SSH) у своєму таску + текстовий екран Vt.
// Від імені користувача сеансу. Закрили застосунок — сеанс завершується (як вікно термінала).
//   клавіатура — усе як на ПК; Shift+PgUp/PgDn — історія, Ctrl+= / Ctrl+- — розмір шрифту
//   без неї    — тап / A: рядок з екранної клавіатури (з Enter, якщо чекає оболонка); довгий тап / Start: меню клавіш;
//                стрілки Лілки — стрілки, Select — Tab; енкодер — історія екрана, а поки працює програма — ↑↓; палець — гортати
// Модальний (command): одразу виконує команду від імені user, вводу й виходу немає (Back, «додому», налаштування — ні),
// лише гортати; команда завершилась (не перезавантажила) — сеанс теж, а журнал лишається, доки не натиснуть будь-що.
// Скидання, резервна копія й відновлення — так (Lua ui.console).
// Для однієї команди (ui.open("terminal", CMD), напр. ssh HOST): від користувача сеансу, ввід — як завжди; скінчилась — будь-що закриває
#include <memory>
#include <string>

#include "system/app.h"

class TerminalApp : public ui::App {
public:
    explicit TerminalApp(std::string command = "");
    TerminalApp(std::string command, std::string user); // модальний
    ~TerminalApp() override;

    struct Session;

protected:
    void onCreate() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void layout(); // розмір сітки під шрифт і екран
    void setFont(int index);
    void paint();
    void drawRow(int y);
    void send(const std::string& bytes);
    bool modalEvent(const nilka::Event& e);
    void typeLine();
    void keysMenu();
    bool keyboard(const nilka::Event& e);
    void arrow(char dir, int mods = 0);

    std::shared_ptr<Session> s;
    lv_obj_t* view = nullptr;
    lv_timer_t* timer = nullptr;
    uint16_t* px = nullptr; // сітка клітинок: RGB565; без PSRAM — I4 (палітра, далі 4 біти на піксель)
    lv_draw_buf_t buf{};
    int font = 0;
    int cols = 0, rows = 0;
    int cursorX = -1, cursorY = -1; // де курсор намальовано
    bool blinkOn = true;
    uint32_t blinkAt = 0;
    int dragY = 0; // палець: звідки рахуємо наступний рядок прокрутки
    std::string command, user; // модальний: що виконати й від кого
    bool modal = false;
};
