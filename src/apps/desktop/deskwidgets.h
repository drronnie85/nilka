#pragma once
// Lua-віджети робочого столу: картки серед ярликів (Menu::addCard). Віджет — як у статусбарі (system/lua/widget.h), лише
// полотно більше; @type desklet, каталог доступних — share/desklets (/rom, пакети — /usr, свої — ~/.local; файли чи ярлики). На столі — ті, на які є
// ярлик (desktop.h). Працюють, лише поки робочий стіл на екрані: один таск від імені користувача сеансу.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <lvgl.h>
#include <nilka.h>

#include "system/i18n.h"
#include "system/lua/widget.h"

namespace deskwidgets {

constexpr const char* KIND = luart::DESKLETS;

// Що відомо про віджет за шляхом (спільне для всіх столів, під ui::Lock): полотно чи рядок, останній стан рядка.
// nullptr — ще не запускався (стіл вгадує: рядок, якщо в тексті немає nilka.draw)
struct Known {
    bool row = false;
    luart::RowState st;
    ui::Lang lang = ui::Lang::En; // якою мовою name / value
};
const Known* known(const std::string& path);
// Ще не відомо — запустити скрипт тут же (у LVGL-таску, один кадр) і запам'ятати: тека відкривається вже з рядками й
// значеннями, без перебудови на очах. Помилка — нічого (known лишається nullptr)
void probe(const std::string& path);

// Полегшена: запуск чекає на пам'ять — рядки й картки стола віддають свій стан Lua (на екрані лишаються останні значення).
// Лічильник; pause(false) без пари не шкодить: таск повернеться туди, де стіл видно. Бере ui::Lock
void pause(bool on);

class Host : public std::enable_shared_from_this<Host> {
public:
    // Колбеки — під ui::Lock; після detach() не кличуться
    using Frame = std::function<void(const std::string& id)>;
    using NoTap = std::function<void(const std::string& id)>;
    using Row = std::function<void(const std::string& id)>; // стан рядка (known(шлях)) змінився
    Host(int w, int h, Frame onFrame, NoTap onNoTap, Row onRow);
    ~Host();

    void start();
    void detach(); // застосунок закривається (під ui::Lock)
    // Далі — під ui::Lock
    void setActive(bool on); // робочий стіл видно
    void restart(); // мова змінилась: віджети — заново (один прохід — навіть коли стіл не видно)
    void setWidgets(const std::vector<luart::WidgetInfo>& ws);
    void tap(const std::string& id); // nilka.tap(); немає такої — onNoTap
    void change(const std::string& id, int v); // рядок-повзунок: change(v)
    static void pauseAll(bool on);
    void refreshSoon(const std::string& id); // рядок: open() пішов окремим запуском — значення перерахувати за мить і ще раз
    const lv_draw_buf_t* picture(const std::string& id) const; // останній кадр; nullptr — ще не було

    const int w, h;

private:
    void run();
    void store(const std::string& id, const void* drawBuf);

    struct Picture {
        std::string id;
        lv_draw_buf_t* buf;
    };
    void rowState(const std::string& id, const std::string& path, const luart::RowState* st);

    Frame onFrame;
    NoTap onNoTap;
    Row onRow;
    std::vector<std::pair<std::string, int>> changes; // під ui::Lock
    std::vector<std::pair<std::string, uint32_t>> later; // під ui::Lock: (id, коли перерахувати)
    bool shown = false; // стіл знову видно — рядки перерахувати (у таску)
    std::vector<Picture> pictures; // під ui::Lock
    std::vector<luart::WidgetInfo> want; // під ui::Lock
    std::vector<std::string> taps; // під ui::Lock
    void ensureTask(); // полегшена: таск — лише поки є рядки й стіл видно (під ui::Lock)
    bool running = false; // під ui::Lock
    bool dirty = true; // під ui::Lock; полегшена: є що рахувати. true — усі рядки
    void touch(bool all = true); // є робота: розбудити таск або запустити
    std::atomic<bool> quit{false}, active{true};
    std::atomic<uint32_t> serial{0}, restarts{0};
    nilka::os::Signal wake;
};

} // namespace deskwidgets
