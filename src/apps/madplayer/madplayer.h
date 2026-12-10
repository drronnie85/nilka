#pragma once
// MadPlayer — програвач музики (ідея з KeiraOS, автори оригіналу — Олексій "Alder" Деркач і Андрій "and3rson" Дунай;
// тут — власна реалізація на LVGL). Формати: WAV, MP3, MOD, MIDI (nilka::audio, потокове декодування).
// Осцилограф із веселкою, назва, час і прогрес (на круглому — дуга по краю).
// Тап / A — пауза; енкодер / ↑↓ — гучність; ←→ / свайп — попередній / наступний трек у папці; Back — вихід (звук зупиняється).
#include <memory>
#include <string>
#include <vector>

#include <nilka.h>

#include "system/app.h"

struct TrackJob;

class MadPlayerApp : public ui::App {
public:
    MadPlayerApp(std::vector<std::string> files, int index);

protected:
    void onCreate() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void start(int i);
    void step(int d);
    void togglePause();
    void changeVolume(int d);
    void refresh();
    static void onTimer(lv_timer_t* t);
    static void onScopeDraw(lv_event_t* e);

    std::vector<std::string> files;
    int index;
    std::shared_ptr<TrackJob> job;
    nilka::audio::Voice voice = 0;
    bool finished = false;
    std::string title, error;
    float dur = 0;
    int16_t samples[256] = {};
    uint32_t hue = 0;
    uint32_t volumeShownAt = 0;

    lv_obj_t* titleLbl = nullptr;
    lv_obj_t* scopeObj = nullptr;
    lv_obj_t* timeLbl = nullptr;
    lv_obj_t* stateLbl = nullptr;
    lv_obj_t* progress = nullptr; // lv_arc (круглий) або lv_bar
    lv_timer_t* timer = nullptr;
};
