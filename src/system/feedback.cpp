#include "feedback.h"

#include <atomic>

#include <lvgl.h>
#include <nilka.h>

#include "ui.h"
#include "users.h"

namespace ui {
namespace feedback {

namespace {
const char* NS = "sound";
bool vibroOn = true;
// Гучність крутять енкодером: запис у NVS на кожен крок зупиняв кеш flash (обидва ядра) — звук «квакав», UI підвисав.
// Тому зберігаємо із затримкою, раз після останньої зміни.
constexpr uint32_t SAVE_DELAY_MS = 1000;
std::atomic<uint32_t> volChangedAt{0};
std::atomic<bool> volDirty{false};

void saveTimer(lv_timer_t*) {
    if (volDirty && nilka::os::millis() - volChangedAt > SAVE_DELAY_MS) {
        volDirty = false;
        users::putPrefInt(NS, "vol", nilka::audio::volume());
    }
}
} // namespace

void reload() {
    volDirty = false;
    nilka::audio::setVolume(users::prefInt(NS, "vol", 70));
    vibroOn = users::prefInt(NS, "vibro", 1) != 0;
}

void begin() {
    reload();
    ui::Lock l;
    lv_timer_create(saveTimer, 300, nullptr);
}

int volume() {
    return nilka::audio::volume();
}

void setVolume(int v) {
    nilka::audio::setVolume(v);
    volChangedAt = nilka::os::millis();
    volDirty = true;
}

bool vibro() {
    return vibroOn;
}

void setVibro(bool on) {
    vibroOn = on;
    users::putPrefInt(NS, "vibro", on ? 1 : 0);
}

void onInput(const nilka::Event& e) {
    if (!vibroOn || !nilka::vibro::available())
        return;
    using T = nilka::EventType;
    if (e.type == T::Rotate) {
        nilka::vibro::play(nilka::vibro::Tick);
    } else if ((e.type == T::Gesture && e.gesture == nilka::Gesture::Tap) || (e.type == T::KeyDown && e.key == nilka::Key::A)) {
        // Клац — трохи пізніше, після обробки тапу: якщо цей тап вимкнув вібро, мотор мовчить
        lv_timer_t* t = lv_timer_create(
            [](lv_timer_t*) {
                if (vibroOn)
                    nilka::vibro::play(nilka::vibro::SharpClick);
            },
            80, nullptr);
        lv_timer_set_repeat_count(t, 1);
    }
}

} // namespace feedback
} // namespace ui
