#pragma once
// Settings -> Display -> Wallpaper: тип (нема / колір / картинка / скрипт) і пункти лише для нього:
// колір — колір; картинка — розміщення й файл; скрипт — файл. Файл — через ui::pickFile.
#include <memory>

#include "system/app.h"
#include "system/widgets/menu.h"

class WallpaperConfigApp : public ui::App {
public:
    WallpaperConfigApp() : App("wallpaper") {
    }

protected:
    void onCreate() override;
    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    void rebuild();
    std::unique_ptr<ui::Menu> menu;
};
