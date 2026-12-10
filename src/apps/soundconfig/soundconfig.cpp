#include "soundconfig.h"

#include <nilka.h>

#include <string>

#include "apps/btspeaker/btspeaker.h"
#include "system/feedback.h"
#include "system/menuapp.h"

namespace {
void testMelody() {
    using N = nilka::buzzer::Note;
    nilka::buzzer::playMelody({N{523, 8}, N{659, 8}, N{784, 8}, N{1047, 4}}, 160);
}
} // namespace

void SoundConfigApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle("Sound");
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
        menu->add(LV_SYMBOL_BLUETOOTH, "Bluetooth speaker", ui::MenuApp::opener<BtSpeakerApp>());
    if (nilka::buzzer::available())
        menu->add(LV_SYMBOL_AUDIO, nilka::buzzer::hardware() ? "Test buzzer" : "Test sound", testMelody);
    refresh();
}

void SoundConfigApp::refresh() {
    if (volumeItem >= 0)
        menu->setText(volumeItem, ("Volume: " + std::to_string(ui::feedback::volume()) + "%").c_str());
    if (vibroItem >= 0)
        menu->setText(vibroItem, ui::feedback::vibro() ? "Vibration: on" : "Vibration: off");
}
