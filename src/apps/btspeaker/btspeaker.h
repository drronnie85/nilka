#pragma once
// Settings -> Sound -> Bluetooth speaker: стан, пошук колонок, підключення (тап по знайденій), відключення, «забути».
// Список оновлюється за nilka::btaudio::revision().
#include <memory>
#include <vector>

#include <btaudio.h>

#include "system/app.h"
#include "system/widgets/menu.h"

class BtSpeakerApp : public ui::App {
public:
    BtSpeakerApp() : App("btspeaker") {
    }

protected:
    void onCreate() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    void rebuild();
    static void onTimer(lv_timer_t* t);

    std::unique_ptr<ui::Menu> menu;
    lv_timer_t* timer = nullptr;
    uint32_t shownRev = 0;
    std::vector<nilka::btaudio::Device> devices;
};
