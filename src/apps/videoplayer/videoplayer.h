#pragma once
// Відео MJPEG (.mjpeg/.mjpg — кадри JPEG підряд, як у вендорського конвертера): на весь екран, до 30 к/с, по колу.
// Таск "video" читає файл і декодує кадр у задній буфер (ui::JpegFrameDecoder), міняє буфери й передає передній
// через ui::pushFrame (як полотно Lua). Тап / A — пауза; ←→ / свайп — попереднє/наступне відео в папці; Back — вийти.
#include <memory>
#include <string>
#include <vector>

#include "system/app.h"

struct VideoState;

class VideoPlayerApp : public ui::App {
public:
    VideoPlayerApp(std::vector<std::string> files, int index);

protected:
    void onCreate() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void step(int d);
    std::vector<std::string> files;
    int index;
    std::string path;
    std::shared_ptr<VideoState> st;
    lv_obj_t* pauseLabel = nullptr;
};
