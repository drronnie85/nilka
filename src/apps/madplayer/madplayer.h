#pragma once
// MadPlayer — музика, зображення й відео в одному застосунку (назва й ідея програвача — з KeiraOS, автори оригіналу —
// Олексій "Alder" Деркач і Андрій "and3rson" Дунай; тут — власна реалізація на LVGL).
// Гортає всі медіафайли папки підряд; вид (mediaview.h) міняється за родом файлу:
//   музика (WAV MP3 MOD MIDI) — audioview.cpp, зображення (BMP PNG JPEG GIF) — imageview.cpp, відео (MJPEG) — videoview.cpp.
// ←→ / свайп — попередній / наступний файл; тап / A — пауза (зображення — назва й розмір); енкодер / ↑↓ — гучність музики,
// для решти — гортання. Трек дограв — наступний трек папки. Back — вихід.
#include <memory>
#include <string>
#include <vector>

#include "system/app.h"

class MediaView;

class MadPlayerApp : public ui::App {
public:
    enum class Kind { None, Audio, Image, Video };
    static Kind kindOf(const std::string& path);
    static void openFile(const std::string& path); // разом з рештою медіафайлів його папки

    MadPlayerApp(std::vector<std::string> files, int index);
    ~MadPlayerApp() override;

protected:
    void onCreate() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void show();
    void step(int d);
    void turn(int d);
    void nextTrack();
    void tick();

    std::vector<std::string> files;
    int index;
    Kind kind = Kind::None;
    std::unique_ptr<MediaView> view;
    bool pending = false;       // index змінився, а вид ще відкриває попередній
    bool scrolled = false;      // гортали енкодером: поки крутять далі — гортання, навіть якщо натрапили на музику
    uint32_t scrolledAt = 0;
    std::shared_ptr<ui::KeepAwake> keep = std::make_shared<ui::KeepAwake>();
    lv_timer_t* timer = nullptr;
};
