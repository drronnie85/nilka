#include "feedback.h"

#include <lvgl.h>
#include <nilka.h>

namespace ui {
namespace feedback {

namespace {
const char* NS = "sound";
bool vibroOn = true;
} // namespace

void begin() {
    nilka::audio::setVolume(nilka::prefs::getInt(NS, "vol", 70));
    vibroOn = nilka::prefs::getInt(NS, "vibro", 1) != 0;
}

int volume() {
    return nilka::audio::volume();
}

void setVolume(int v) {
    nilka::audio::setVolume(v);
    nilka::prefs::putInt(NS, "vol", nilka::audio::volume());
}

bool vibro() {
    return vibroOn;
}

void setVibro(bool on) {
    vibroOn = on;
    nilka::prefs::putInt(NS, "vibro", on ? 1 : 0);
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
