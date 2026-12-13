#pragma once
// Settings -> Пакети (system/pkg): встановлені пакети (тап — сторінка: відкрити, налаштування, видалити з питанням
// «видалити також дані?»), «Встановити з файлу» — ui::pickFile(.zip). Files відкриває .zip пакета тут же (askInstall).
// Встановлення / видалення — у таску "pkg" (хуки install.lua можуть бути довгими), результат — ui::notify.
#include <memory>
#include <string>
#include <vector>

#include "system/app.h"
#include "system/widgets/menu.h"

namespace pkg {
struct Info;
}

class PackagesApp : public ui::App {
public:
    PackagesApp() : App("packages") {
    }
    // Спитати й встановити пакет з zip (false — це не пакет: немає install.lua)
    static bool askInstall(const std::string& zipPath);
    static std::string title(const pkg::Info& i); // назва для показу (перекладений @name головного скрипта / title / name)
    static bool busy(); // іде встановлення / видалення

protected:
    void onCreate() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override {
        return menu->handle(e);
    }

private:
    void rebuild();
    static std::string signature();
    static void onTimer(lv_timer_t* t);

    std::unique_ptr<ui::Menu> menu;
    lv_timer_t* timer = nullptr;
    std::string shown;
};

class PackageApp : public ui::App {
public:
    explicit PackageApp(std::string name) : App("package"), name(std::move(name)) {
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

    std::string name;
    std::unique_ptr<ui::Menu> menu;
    lv_timer_t* timer = nullptr;
    std::string shown;
};
