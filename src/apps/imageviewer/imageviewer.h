#pragma once
// Перегляд зображень (BMP, PNG, JPEG, анімований GIF): на весь екран, вписане в екран зі збереженням пропорцій.
// GIF — lv_gif (кадри декодує LVGL у своєму таску; файл цілком у PSRAM).
// Декодування — у фоновому таску. Енкодер / стрілки / свайпи — попереднє / наступне в папці; тап — назва й розмір.
#include <memory>
#include <string>
#include <vector>

#include "system/app.h"

struct ImageJob;

class ImageViewerApp : public ui::App {
public:
    ImageViewerApp(std::vector<std::string> files, int index);

protected:
    void onCreate() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void load(int i);
    void step(int d);
    bool loadGif(const std::string& path);
    void dropGif();
    static void onTimer(lv_timer_t* t);

    std::vector<std::string> files;
    int index;
    std::shared_ptr<ImageJob> job;
    lv_obj_t* img = nullptr;
    lv_obj_t* info = nullptr;
    lv_obj_t* status = nullptr;
    lv_draw_buf_t* buf = nullptr;
    lv_timer_t* timer = nullptr;
    bool infoShown = false;
    lv_obj_t* gif = nullptr;
    uint8_t* gifData = nullptr;
    lv_image_dsc_t gifDsc{};
};
