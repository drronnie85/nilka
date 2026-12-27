#pragma once
// Запуск Lua-скрипта з консоллю на екрані. Скрипт — в окремому таску; print -> консоль (і в лог).
// Back / закриття — перериває скрипт. Енкодер / стрілки — прокрутка консолі.
#include <memory>
#include <string>
#include <vector>

#include "system/app.h"

struct LuaRun; // стан, спільний для застосунку і таску скрипта

class LuaRunnerApp : public ui::App {
public:
    explicit LuaRunnerApp(std::string path, std::vector<std::string> args = {});
    // Lua-застосунок без консолі (екрани — ui.Menu і діалоги скрипта): print -> журнал, помилка -> повідомлення.
    // Той самий шлях, поки скрипт ще працює, вдруге не запускається
    // userArgs — аргументи-файли вибрав користувач (Файли: «Відкрити»): застосунку доступні без дозволу files
    static void launch(const std::string& path, std::vector<std::string> args = {}, bool userArgs = false);
    // Запустити ще раз з новими аргументами: працює — після його завершення (напр. мова: екрани закрили, відкрити знову)
    // Команда оболонки від root (uid 0 має бути вже в того, хто кличе), коли скрипт script завершиться; на екрані — title і
    // останній рядок виводу, далі ok чи помилка повідомленням і знову script з args. Без PSRAM пам'яті на TLS поруч з екраном немає
    static void runAlone(const std::string& cmd, const std::string& title, const std::string& ok, const std::string& script,
                         std::vector<std::string> args);
    // Те саме для завантажень застосунку (Lua http.download): від його імені й з його дозволами; image — розгорнути PNG у сирий
    // файл для display.image_file. Назад — скасувати (застосунок тоді не відкривається)
    struct Fetch {
        std::string url, file;
        bool image;
    };
    static void download(std::vector<Fetch> items, const std::string& title, const std::string& script);
    static void relaunch(const std::string& path, std::vector<std::string> args = {});
    // Екрани Lua-застосунку (rom/apps/appinfo, модуль appconfig): what — "settings", "details", "reset", "clear"
    static void appInfo(const char* what, const std::string& script, const std::string& title = "");

protected:
    void onCreate() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override;

private:
    static void onTimer(lv_timer_t* t);
    void pump(); // забрати вивід скрипта в консоль

    std::string path;
    std::vector<std::string> args;
    std::shared_ptr<LuaRun> run;
    lv_obj_t* box = nullptr;
    lv_obj_t* log = nullptr;
    lv_obj_t* status = nullptr;
    lv_timer_t* timer = nullptr;
    std::string text;
    bool finishedShown = false;
};
