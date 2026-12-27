#include "appmanager.h"

#include "src/display/lv_display_private.h"

#include <atomic>
#include <vector>

#include "screensaver.h"
#include "statusbar.h"
#include "ui.h"
#include "system/users.h"
#include "system/wallpaper.h"

namespace ui {

namespace {

constexpr uint32_t ANIM_MS = 220;

std::vector<App*> stack;
std::function<void()> settingsLauncher;
std::function<App*(App*)> reviver;
App* settingsApp = nullptr; // відкриті налаштування (destroy скидає)

// rebuild(hold): старі застосунки (onDestroy вже був), чий екран ще видно
constexpr uint32_t HOLD_MS = 4000;
std::atomic<bool> held{false};
std::vector<App*> heldApps;
lv_timer_t* heldTimer = nullptr;

} // namespace

// ---------------------------------------------------------------- App

App::App(const char* name) : appName(name) {
}

App::~App() {
    if (grp)
        lv_group_delete(grp);
}

void App::close() {
    AppManager::close(this);
}

// ---------------------------------------------------------------- AppManager

namespace {

void onScreenDeleted(lv_event_t* e) {
    // Екран видалено (після анімації закриття) — тепер можна видалити і сам застосунок
    delete static_cast<App*>(lv_event_get_user_data(e));
}

} // namespace

// Зі шпалерами екрани прозорі: «наїзд» показав би одне меню крізь інше. Тоді — зсув: екрани йдуть поруч,
// шпалери (нижній шар) стоять і малюються раз на кадр.
lv_screen_load_anim_t moveAnim(lv_screen_load_anim_t a) {
    switch (a) {
    case LV_SCR_LOAD_ANIM_OVER_TOP:
    case LV_SCR_LOAD_ANIM_OUT_TOP:
        return LV_SCR_LOAD_ANIM_MOVE_TOP;
    case LV_SCR_LOAD_ANIM_OVER_BOTTOM:
    case LV_SCR_LOAD_ANIM_OUT_BOTTOM:
        return LV_SCR_LOAD_ANIM_MOVE_BOTTOM;
    case LV_SCR_LOAD_ANIM_OVER_LEFT:
    case LV_SCR_LOAD_ANIM_OUT_LEFT:
        return LV_SCR_LOAD_ANIM_MOVE_LEFT;
    case LV_SCR_LOAD_ANIM_OVER_RIGHT:
    case LV_SCR_LOAD_ANIM_OUT_RIGHT:
        return LV_SCR_LOAD_ANIM_MOVE_RIGHT;
    default:
        return a;
    }
}

struct AppAccess {
    // Вміст — у safe-зоні; прямокутний екран: смужка статусбару зверху (pad_top зсуває і дочірні з lv_pct)
    static void layout(App* app) {
        const Screen& s = screen();
        const int32_t bar = (!s.round && !app->fullscreen) ? statusbar::HEIGHT : 0;
        lv_obj_set_style_pad_top(app->scr, bar, 0);
        lv_obj_set_pos(app->body, s.safe.x1, s.safe.y1);
        lv_obj_set_size(app->body, s.safeW(), s.safeH() - bar);
    }

    static void create(App* app) {

        app->scr = lv_obj_create(nullptr);
        lv_obj_remove_flag(app->scr, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(app->scr, onScreenDeleted, LV_EVENT_DELETE, app);

        app->body = lv_obj_create(app->scr);
        lv_obj_remove_style_all(app->body);
        layout(app);
        if (!app->fullscreen && app->wallpaper)
            wallpaper::attach(app->scr); // шпалери — найнижчий шар кожного звичайного екрана
        lv_obj_remove_flag(app->body, LV_OBJ_FLAG_SCROLLABLE);

        app->grp = lv_group_create();
        lv_group_set_wrap(app->grp, true);

        // Віджети, створені в onCreate, автоматично потрапляють у групу застосунку
        lv_group_t* prev = lv_group_get_default();
        lv_group_set_default(app->grp);
        app->onCreate();
        lv_group_set_default(prev);
    }

    // Екран під закритим відкриває й таск скрипта (canvasGc): його обмеження (мітка застосунку) — не для стола, що перечитує теку
    static void shown(App* app) {
        const nilka::os::NoAppTag sys;
        app->onShow();
    }

    static void show(App* app, lv_screen_load_anim_t anim, bool deletePrev) {
        if (held) { // на екрані — старий; цей покаже release(), якщо лишиться верхнім
            shown(app);
            return;
        }
        lv_indev_set_group(encoderIndev(), app->grp);
        statusbar::setVisible(!app->fullscreen);
        lv_screen_load_anim(app->scr, wallpaper::active() ? moveAnim(anim) : anim, ANIM_MS, 0, deletePrev);
        shown(app);
    }

    // Одразу, без анімації (lv_screen_load_anim навіть з NONE міняє активний екран лише після затримки)
    static void showNow(App* app, bool notify = true) {
        lv_indev_set_group(encoderIndev(), app->grp);
        statusbar::setVisible(!app->fullscreen);
        lv_screen_load(app->scr);
        if (notify)
            shown(app);
    }

    static void hide(App* app) {
        app->onHide();
    }
    static void destroy(App* app) {
        if (app == settingsApp)
            settingsApp = nullptr;
        app->onDestroy();
        if (app->onClose) {
            auto cb = std::move(app->onClose);
            cb();
        }
    }
    static bool event(App* app, const nilka::Event& e) {
        return app->onEvent(e);
    }
    static bool language(App* app) {
        return app->onLanguage();
    }
    static bool& closing(App* app) {
        return app->closing;
    }
    static bool ownsScreen(const App* app) {
        return app->fullscreen || !app->wallpaper;
    }
    static lv_obj_t* scr(App* app) {
        return app->scr;
    }
};

void AppManager::start(App* root) {
    stack.push_back(root);
    AppAccess::create(root);
    AppAccess::show(root, LV_SCR_LOAD_ANIM_NONE, true); // видаляємо порожній стартовий екран LVGL
}

void AppManager::open(App* app) {
    if (App* t = top())
        AppAccess::hide(t);
    stack.push_back(app);
    AppAccess::create(app);
    AppAccess::show(app, LV_SCR_LOAD_ANIM_OVER_TOP, false); // новий виїжджає знизу вгору поверх
    screensaver::wake(); // тривога, діалог сервісу — показати, навіть якщо екран спить
}

void AppManager::close(App* app, lv_screen_load_anim_t anim) {
    if (stack.size() <= 1 || stack.front() == app)
        return; // корінь не закриваємо
    bool& closing = AppAccess::closing(app);
    if (closing)
        return;
    closing = true;

    if (app == top()) {
        AppAccess::hide(app);
        AppAccess::destroy(app);
        stack.pop_back();
        if (reviver) {
            const nilka::os::NoAppTag sys;
            if (App* a = reviver(top())) {
                stack.push_back(a);
                AppAccess::create(a);
            }
        }
        // Повертаємось до попереднього; старий екран видалиться після анімації -> onScreenDeleted
        AppAccess::show(top(), anim, true);
        if (held)
            lv_obj_delete_async(AppAccess::scr(app)); // показу не було — видалити самим
        return;
    }

    // Не верхній — прибираємо мовчки
    for (auto it = stack.begin(); it != stack.end(); ++it) {
        if (*it == app) {
            stack.erase(it);
            break;
        }
    }
    AppAccess::destroy(app);
    // Наступний екран ще в'їжджає — LVGL тримає цей як поточний чи попередній: стерти після анімації
    lv_timer_create([](lv_timer_t* t) {
        auto* scr = static_cast<lv_obj_t*>(lv_timer_get_user_data(t));
        if (scr == lv_screen_active() || scr == lv_display_get_screen_prev(nullptr) || scr == lv_display_get_default()->scr_to_load)
            return;
        lv_timer_delete(t);
        lv_obj_delete(scr);
    }, 20, AppAccess::scr(app));
}

namespace {

// Анімація закриття «за жестом»: застосунок їде туди, куди тягнули палець,
// відкриваючи попередній екран під собою (OUT_*). Кнопка — дзеркально до відкриття (вниз).
lv_screen_load_anim_t closeAnimFor(const nilka::Event& e) {
    if (e.type != nilka::EventType::Gesture)
        return LV_SCR_LOAD_ANIM_OUT_BOTTOM;
    switch (nilka::swipeDirection(e.gesture)) {
        case nilka::Gesture::SwipeDown:
            return LV_SCR_LOAD_ANIM_OUT_BOTTOM;
        case nilka::Gesture::SwipeUp:
            return LV_SCR_LOAD_ANIM_OUT_TOP;
        case nilka::Gesture::SwipeLeft:
            return LV_SCR_LOAD_ANIM_OUT_LEFT;
        case nilka::Gesture::SwipeRight:
            return LV_SCR_LOAD_ANIM_OUT_RIGHT;
        default:
            return LV_SCR_LOAD_ANIM_OUT_BOTTOM;
    }
}

} // namespace

bool AppManager::holding() {
    return held;
}

void AppManager::release() {
    if (!held)
        return;
    held = false;
    lv_timer_delete(heldTimer);
    heldTimer = nullptr;
    lv_indev_enable(nullptr, true);
    for (lv_indev_t* d = lv_indev_get_next(nullptr); d; d = lv_indev_get_next(d))
        lv_indev_wait_release(d); // палець, що ще лежить, — не тап по новому екрану
    AppAccess::showNow(top(), false); // onShow уже був
    for (App* a : heldApps)
        lv_obj_delete_async(AppAccess::scr(a));
    heldApps.clear();
}

void AppManager::rebuild(std::vector<App*> apps, bool hold) {
    if (apps.empty())
        return;
    release();
    // Без PSRAM старі й нові екрани разом не вміщаються (зміна теми з Параметрів — падіння в LVGL): старі — геть одразу,
    // поки будуються нові, видно порожній екран. Лише для hold: решта кличе rebuild з подій самого старого екрана
    const bool lean = NILKA_LITE && hold;
    if (lean || !top() || AppAccess::ownsScreen(top()))
        hold = false; // полотно малює у свої буфери, які звільнить, щойно його закрили
    // Старі: onHide/onDestroy зараз, екрани (і самі App — onScreenDeleted) — асинхронно, після показу нового
    if (App* t = top())
        AppAccess::hide(t);
    std::vector<App*> old;
    old.swap(stack);
    for (auto it = old.rbegin(); it != old.rend(); ++it)
        AppAccess::destroy(*it);
    lv_obj_t* blank = nullptr;
    if (lean) {
        blank = lv_obj_create(nullptr);
        lv_screen_load(blank);
        for (App* a : old)
            lv_obj_delete(AppAccess::scr(a));
        old.clear();
    }
    for (App* a : apps) {
        stack.push_back(a);
        AppAccess::create(a);
    }
    if (hold) {
        for (App* a : old)
            AppAccess::closing(a) = true; // «назад» на старому екрані вже нічого не закриває
        heldApps = std::move(old);
        held = true;
        lv_indev_enable(nullptr, false);
        heldTimer = lv_timer_create([](lv_timer_t*) { release(); }, HOLD_MS, nullptr);
        AppAccess::show(top(), LV_SCR_LOAD_ANIM_NONE, false);
        return;
    }
    AppAccess::showNow(top());
    if (blank)
        lv_obj_delete(blank);
    for (App* a : old)
        lv_obj_delete_async(AppAccess::scr(a));
}

void AppManager::retranslate() {
    const std::vector<App*> all = stack;
    for (App* app : all)
        if (!AppAccess::language(app) && app != top())
            close(app);
}

void AppManager::relayout() {
    for (App* app : stack)
        AppAccess::layout(app);
}

App* AppManager::top() {
    return stack.empty() ? nullptr : stack.back();
}

App* AppManager::below(const App* app) {
    for (size_t i = 1; i < stack.size(); i++)
        if (stack[i] == app)
            return stack[i - 1];
    return nullptr;
}

bool AppManager::dispatch(const nilka::Event& e) {
    if (held)
        return true; // новий екран ще не видно
    App* app = top();
    if (!app)
        return false;
    if (AppAccess::event(app, e))
        return true;
    if (e.action == nilka::Action::Back && stack.size() > 1) {
        close(app, closeAnimFor(e));
        return true;
    }
    if (e.action == nilka::Action::Home) {
        home(closeAnimFor(e));
        return true;
    }
    if (e.action == nilka::Action::Settings && settingsLauncher) {
        openSettings();
        return true;
    }
    return false;
}

void AppManager::home(lv_screen_load_anim_t anim) {
    if (stack.size() <= 1)
        return;
    App* t = top();
    if (reviver)
        reviver(nullptr);
    // Проміжні — мовчки (close не-верхнього), потім верхній з анімацією — під ним уже корінь
    const std::vector<App*> middle(stack.begin() + 1, stack.end() - 1);
    for (App* a : middle)
        close(a);
    close(t, anim);
}

void AppManager::setRevive(std::function<App*(App*)> fn) {
    reviver = std::move(fn);
}

void AppManager::setSettings(std::function<void()> launcher) {
    settingsLauncher = std::move(launcher);
}

void AppManager::markSettings(App* app) {
    settingsApp = app;
}

void AppManager::openSettings() {
    if (users::session().empty())
        return; // екран входу — без налаштувань
    if (settingsApp) {
        // Уже в стеку — закрити все над ними (проміжні мовчки, верхній — з анімацією)
        for (size_t i = 0; i < stack.size(); i++)
            if (stack[i] == settingsApp) {
                if (reviver)
                    reviver(nullptr);
                const std::vector<App*> above(stack.begin() + long(i) + 1, stack.end());
                for (size_t k = 0; k + 1 < above.size(); k++)
                    close(above[k]);
                if (!above.empty())
                    close(above.back());
                return;
            }
        settingsApp = nullptr;
    }
    if (settingsLauncher)
        settingsLauncher(); // відкриє сам (Lua-застосунок — асинхронно), корінь позначить markSettings
}

} // namespace ui
