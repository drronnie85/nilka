#pragma once
// Settings -> Застосунки -> Пакети (system/pkg): встановлені пакети (тап — сторінка: відкрити, налаштування, оновити, видалити з
// питанням «видалити також дані?» і попередженням, якщо від пакета залежать інші), «Доступні» — пакети репозиторіїв
// (кеш індексів pkg.lua: `pkg avail`), «Оновити все» (`pkg upgrade`), «Оновити списки» (`pkg update`),
// «Встановити з файлу» — ui::pickFile(.zip). Files відкриває .zip пакета тут же (askInstall).
// Дії — у таску "pkg" (хуки install.lua, завантаження), команди репозиторію — rom/bin/pkg.lua; результат — ui::notify.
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
    static std::string signature(); // стан для перемальовування (встановлені, список репозиторіїв, дія)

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
    std::string shown;
};

// Пакети репозиторіїв, яких ще немає на пристрої
class RepoApp : public ui::App {
public:
    RepoApp() : App("repo") {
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
