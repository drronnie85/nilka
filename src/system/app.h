#pragma once
// Застосунок nilka: власний LVGL-екран + група фокусу + обробка подій вводу.
// Усі колбеки викликаються з LVGL-таску під ui::Lock — можна одразу lv_*.
//
// Життєвий цикл (керує AppManager):
//   onCreate  — один раз: побудувати UI у content() / screen()
//   onShow    — застосунок став верхнім (після відкриття або повернення з іншого)
//   onHide    — поверх відкрили інший застосунок
//   onDestroy — перед видаленням (екран і віджети ще живі)
#include <lvgl.h>

#include <functional>
#include <memory>
#include <nilka.h>

#include "keepawake.h"
#include "screen.h"

namespace ui {

class App {
public:
    explicit App(const char* name);
    virtual ~App();
    const char* name() const {
        return appName;
    }
    void close(); // закрити цей застосунок (безпечно і з onEvent/колбеків; з LVGL-таску або під Lock)

    // Викликається в LVGL-таску, коли застосунок закрито (після onDestroy, до видалення об'єкта)
    void setOnClose(std::function<void()> cb) {
        onClose = std::move(cb);
    }

    void setKeepAwake(std::shared_ptr<KeepAwake> k) {
        keep = std::move(k);
    }
    const KeepAwake* keepAwake() const {
        return keep && keep->on ? keep.get() : nullptr;
    }

    // Ривок енкодером праворуч — A, ліворуч — B, а кроки на мить притримуються. false — усі кроки одразу, без
    // жестів (гра, що керує енкодером)
    virtual bool spinGestures() const {
        return true;
    }

protected:
    virtual void onCreate() {
    }
    virtual void onShow() {
    }
    virtual void onHide() {
    }
    virtual void onDestroy() {
    }
    // Мова змінилась (AppManager::retranslate): оновити підписи. false — не вміє: якщо екран не верхній, закрити його
    virtual bool onLanguage() {
        return true;
    }
    // true — подію оброблено (далі не йде: ні в LVGL-фокус, ні в «назад» за замовчуванням)
    virtual bool onEvent(const nilka::Event&) {
        return false;
    }

    lv_obj_t* screen() const {
        return scr;
    } // увесь екран
    lv_obj_t* content() const {
        return body;
    } // контейнер у безпечній зоні
    lv_group_t* group() const {
        return grp;
    } // фокус-навігація (Rotate / стрілки, A = ENTER)
    const Screen& display() const {
        return ui::screen();
    }
    // Повноекранний: без статусбару (і без відступу під нього). Викликати в конструкторі — до відкриття.
    void setFullscreen(bool on) {
        fullscreen = on;
    }
    // Застосунок сам заповнює весь екран (полотно, відео) — шпалер під ним немає: Lua-шпалери не працюють у фоні,
    // LVGL не перемальовує їх під ним. У конструкторі.
    void setWallpaper(bool on) {
        wallpaper = on;
    }

private:
    friend struct AppAccess; // доступ для AppManager (appmanager.cpp)
    const char* appName;
    lv_obj_t* scr = nullptr;
    lv_obj_t* body = nullptr;
    lv_group_t* grp = nullptr;
    bool closing = false;
    bool fullscreen = false;
    bool wallpaper = true;
    std::function<void()> onClose;
    std::shared_ptr<KeepAwake> keep;
};

} // namespace ui
