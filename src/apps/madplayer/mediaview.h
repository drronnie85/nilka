#pragma once
// Вид MadPlayer для одного роду файлів (музика, зображення, відео). Живе, поки гортають файли цього роду; віджети — у
// власному контейнері root на весь екран (safe — безпечна зона в ньому). Усі виклики — з LVGL-таску під ui::Lock.
#include <lvgl.h>

#include <memory>
#include <string>

constexpr uint32_t VOLUME_SHOW_MS = 1500;
std::string volumeText(); // "<значок> 70%"

class MediaView {
public:
    explicit MediaView(lv_obj_t* screen);
    virtual ~MediaView(); // видаляє root з усім вмістом
    MediaView(const MediaView&) = delete;
    MediaView& operator=(const MediaView&) = delete;

    // pos — "3/12" або "" (файл один)
    virtual void open(const std::string& path, const std::string& pos) = 0;
    virtual bool busy() const { // ще відкриває попередній — open() не кликати
        return false;
    }
    virtual void activate() = 0; // тап / A
    virtual void tick() { // кожні 33 мс
    }
    virtual void showVolume() = 0; // гучність змінили — показати (VOLUME_SHOW_MS)
    virtual bool ended() { // дограв — true один раз
        return false;
    }
    virtual bool keepAwake() const { // не гасити екран
        return false;
    }

protected:
    lv_obj_t* scr;
    lv_obj_t* root;
    lv_obj_t* safe;
};

std::unique_ptr<MediaView> makeAudioView(lv_obj_t* screen);
std::unique_ptr<MediaView> makeImageView(lv_obj_t* screen);
std::unique_ptr<MediaView> makeVideoView(lv_obj_t* screen);
