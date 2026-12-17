#include "screensaver.h"

#include <algorithm>

#include <nilka.h>

#include "system/app.h"
#include "system/appmanager.h"
#include "system/ui.h"
#include "system/users.h"
#include "system/wallpaper.h"

namespace ui {
namespace screensaver {

namespace {

constexpr const char* NS = "screensaver";
constexpr uint32_t SWALLOW_MS = 300; // після пробудження: решта того самого жесту / оберту — теж не застосункам

class SaverApp;
SaverApp* app = nullptr;
uint32_t lastInput = 0;
uint32_t wokeAt = 0;
bool waking = false;    // ще ковтаємо ввід, яким розбудили
bool touching = false;

class SaverApp : public App {
public:
    explicit SaverApp(std::string f) : App("screensaver"), path(std::move(f)) {
        setFullscreen(true);
    }

protected:
    void onCreate() override {
        app = this;
        wallpaper::attach(screen()); // прозорий екран над шпалерами (повноекранним AppManager їх не дає)
        wallpaper::setOverride(path);
    }
    void onHide() override {
        // Поверх щось відкрили (тривога, діалог) — заставка своє відпрацювала. Не одразу: її екран ще їде в анімації переходу
        lv_timer_t* t = lv_timer_create([](lv_timer_t*) {
            if (app && AppManager::top() != app)
                app->close();
        }, 600, nullptr);
        lv_timer_set_repeat_count(t, 1);
    }
    void onDestroy() override {
        app = nullptr;
        lastInput = nilka::os::millis();
        wallpaper::setOverride("");
    }

private:
    std::string path;
};

bool exists(const std::string& p) {
    nilka::fs::Entry e;
    return !p.empty() && nilka::fs::stat(p, e);
}

// Без живлення екрана немає й звуку (NILKA_POWER_AUDIO) — поки щось грає, не вимикати, а заграло — увімкнути
bool soundNeedsPower() {
#ifdef NILKA_POWER_AUDIO
    return nilka::audio::outputActive();
#else
    return false;
#endif
}

void tickOff() {
    const int off = offMinutes();
    if (off > 0 && nilka::os::millis() - lastInput >= uint32_t(off) * 60000 && !soundNeedsPower())
        setScreenPower(false);
}

void tick(lv_timer_t*) {
    if (!screenPowered()) {
        if (soundNeedsPower())
            wake();
        return;
    }
    if (app && nilka::os::millis() - lastInput >= 60000)
        tickOff();
    if (app || nilka::os::millis() - lastInput < 60000) // менше хвилини не буває — налаштування не читаємо
        return;
    App* top = AppManager::top();
    if (!top || top->keepAwake() || nilka::usbdrive::state() != nilka::usbdrive::State::Off) {
        lastInput = nilka::os::millis(); // після відео чи карти — відлік спочатку
        return;
    }
    tickOff();
    if (screenPowered() && nilka::os::millis() - lastInput >= uint32_t(minutes()) * 60000)
        show();
}

} // namespace

std::string file() {
    return users::prefString(NS, "file", "");
}

int minutes() {
    return std::max(1, std::min(users::prefInt(NS, "minutes", DEFAULT_MINUTES), MAX_MINUTES));
}

void setFile(const std::string& f) {
    users::putPrefString(NS, "file", f);
}

void setMinutes(int m) {
    users::putPrefInt(NS, "minutes", std::max(1, std::min(m, MAX_MINUTES)));
}

int offMinutes() {
    return std::max(0, std::min(users::prefInt(NS, "off", DEFAULT_OFF), MAX_MINUTES));
}

void setOffMinutes(int m) {
    users::putPrefInt(NS, "off", std::max(0, std::min(m, MAX_MINUTES)));
}

std::string inhibitedBy() {
    const App* top = AppManager::top();
    const KeepAwake* k = top ? top->keepAwake() : nullptr;
    return k ? k->who : std::string();
}

void screenOff() {
    setScreenPower(false);
}

void wake() {
    lastInput = nilka::os::millis(); // і коли екран світить: нове вікно поверх заставки — інакше він тут же згас би
    if (!screenPowered())
        setScreenPower(true);
}

bool show() {
    if (app)
        return true;
    const std::string f = file();
    if (!exists(f))
        return false;
    const uint32_t t = lastInput;
    AppManager::open(new SaverApp(f));
    lastInput = t; // open() — це wake(); до вимкнення екрана рахуємо від вводу, а не від заставки
    return true;
}

bool active() {
    return app != nullptr;
}

bool onInput(const nilka::Event& e) {
    const uint32_t now = nilka::os::millis();
    lastInput = now;
    if (e.type == nilka::EventType::TouchDown)
        touching = true;
    else if (e.type == nilka::EventType::TouchUp)
        touching = false;
    if (app || !screenPowered()) {
        if (app)
            app->close();
        wake();
        waking = true;
        wokeAt = now;
        return true;
    }
    if (!waking)
        return false;
    if (now - wokeAt < SWALLOW_MS) {
        if (touching || e.type == nilka::EventType::TouchUp)
            wokeAt = now;
        return true;
    }
    if ((touching && e.type != nilka::EventType::TouchDown) || e.type == nilka::EventType::KeyRepeat ||
        e.type == nilka::EventType::KeyUp) { // палець чи кнопку, якою розбудили, ще не відпустили
        wokeAt = now;
        return true;
    }
    waking = false;
    return false;
}

void begin() {
    lastInput = nilka::os::millis();
    lv_timer_create(tick, 250, nullptr);
}

} // namespace screensaver
} // namespace ui
