#include "soundconfig.h"

#include <nilka.h>

#include <string>

#include "apps/btspeaker/btspeaker.h"
#include "system/feedback.h"
#include "system/menuapp.h"
#include "system/i18n.h"

namespace {
void testMelody() {
    using N = nilka::buzzer::Note;
    nilka::buzzer::playMelody({N{523, 8}, N{659, 8}, N{784, 8}, N{1047, 4}}, 160);
}

// Тест динаміка/навушників (audio): те саме арпеджіо синусом, ноти — з lv_timer
void testSound() {
    static const float NOTES[] = {523.25f, 659.25f, 783.99f, 1046.5f};
    static int next = 0;
    static lv_timer_t* timer = nullptr;
    next = 0;
    if (timer)
        return; // уже грає
    timer = lv_timer_create(
        [](lv_timer_t* t) {
            const int n = int(sizeof(NOTES) / sizeof(NOTES[0]));
            nilka::audio::tone(NOTES[next], next == n - 1 ? 400 : 180, nilka::audio::Wave::Sine, 70);
            if (++next >= n) {
                lv_timer_delete(t);
                timer = nullptr;
            }
        },
        190,
        nullptr
    );
    lv_timer_ready(timer);
}
} // namespace

void SoundConfigApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(ui::tr("Sound"));
    menu->setBack([this] {
        close();
    });
    int n = 0;
    if (nilka::audio::available()) {
        volumeItem = n++;
        menu->add(LV_SYMBOL_VOLUME_MAX, "", [this] {
            int v = ui::feedback::volume() + 10;
            ui::feedback::setVolume(v > 100 ? 0 : v);
            nilka::audio::tone(880, 120, nilka::audio::Wave::Sine, 60);
            refresh();
        });
    }
    if (nilka::vibro::available()) {
        vibroItem = n++;
        menu->add(LV_SYMBOL_BELL, "", [this] {
            ui::feedback::setVibro(!ui::feedback::vibro());
            if (ui::feedback::vibro())
                nilka::vibro::play(nilka::vibro::StrongClick); // увімкнули — один раз; вимкнули — тиша
            refresh();
        });
    }
    if (nilka::btaudio::available())
        menu->add(LV_SYMBOL_BLUETOOTH, ui::tr("Bluetooth speaker"), ui::MenuApp::opener<BtSpeakerApp>());
    // Динамік/навушники (audio) і справжній баззер — окремо; без баззера buzzer емулюється через audio
    if (nilka::audio::available())
        menu->add(LV_SYMBOL_AUDIO, ui::tr("Test sound"), testSound);
    if (nilka::buzzer::hardware())
        menu->add(LV_SYMBOL_BELL, ui::tr("Test buzzer"), testMelody);
    refresh();
}

void SoundConfigApp::refresh() {
    if (volumeItem >= 0)
        menu->setText(volumeItem, (std::string(ui::tr("Volume")) + "\t" + std::to_string(ui::feedback::volume()) + "%").c_str());
    if (vibroItem >= 0)
        menu->setText(vibroItem, ui::trPair("Vibration", ui::feedback::vibro() ? "on" : "off").c_str());
}
