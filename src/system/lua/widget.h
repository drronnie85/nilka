#pragma once
// Lua-віджет — маленький застосунок, що малює себе сам (display.* на прозорому полотні w x h, nilka.init/update/draw,
// nilka.fps), а цикл веде хост: статусбар (system/statusbar) або робочий стіл (apps/desktop). Один об'єкт — один Lua-стан;
// усі методи — з таску хоста. Кадр, довший за ліміт, зупиняє віджет; за 30 с — ще одна спроба.
#include <stdint.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "manifest.h"
#include "runtime.h"

namespace luart {

struct WidgetInfo {
    std::string id, path, name, icon, desc;
};
// Каталоги віджетів: share/desklets (віджети стола, @type desklet) і share/applets (статусбару, @type applet) у /rom, /usr,
// ~/.local. У каталозі — файли NAME.lua, папки NAME/NAME.lua або ярлики NAME.link на віджет деінде (відносний — від каталогу)
constexpr const char* DESKLETS = "desklets";
constexpr const char* APPLETS = "applets";
// Наявні віджети (без повторів, за назвою) з каталогу kind: ~/.local > /usr > /rom; лише з відповідним @type
std::vector<WidgetInfo> listWidgets(const std::string& kind);

// "a, b,c" <-> список без повторів (налаштування хостів)
std::vector<std::string> splitIds(const std::string& s);
std::string joinIds(const std::vector<std::string>& v);

class Widget {
public:
    // Спільний стан Lua для вбудованих віджетів (/rom/share) одного хоста: модулі ОС і бібліотеки — один раз на всіх.
    // Віджети пакетів і користувача — завжди у власному стані (дозволи, чужі глобальні).
    class Pool;
    static std::shared_ptr<Pool> makePool(const std::string& tag);

    struct Spec {
        std::string tag; // у журналі: "[tag] id: ..."
        std::string id, path;
        int w, h;
        std::function<bool()> stale; // хост завершується: перервати й мовчати
        std::function<void(const void* drawBuf)> frame; // під ui::Lock; nullptr — полотно знищено
        std::function<void(const RowState* row)> row; // без блокування: стан рядка після кадру; nullptr — це полотно
        std::shared_ptr<Pool> pool; // порожній — власний стан
    };
    explicit Widget(Spec spec);
    ~Widget();
    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;

    const std::string& id() const {
        return s.id;
    }
    const std::string& path() const {
        return s.path;
    }
    bool failed() const {
        return fail;
    }
    void start();
    void stop();
    uint32_t step(); // кадр, якщо час; -> скільки мс до наступного
    void checkConfig(); // @config змінився (luart::configSerial) — перезапустити
    bool tap(); // nilka.tap() скрипта; false — такої функції немає
    void change(int v); // рядок-повзунок: change(v) скрипта, потім — новий стан
    void refresh(); // рядок: перерахувати значення зараз

private:
    class Log;
    bool startShared(); // false — не для спільного стану
    bool expired() const;
    void drawn(const void* buf);
    bool limited(uint32_t ms, const std::function<bool()>& fn); // виклик Lua з лімітом часу

    Spec s;
    std::unique_ptr<Log> out;
    std::unique_ptr<Context> ctx; // новий на кожен запуск
    lua_State* L = nullptr;
    int slot = -1; // >= 0 — у спільному стані (L — його)
    std::atomic<uint32_t> busy{0}; // millis() початку виклику (0 — не виконується)
    std::atomic<uint32_t> limit{0};
    uint32_t due = 0, last = 0;
    bool first = true;
    bool fail = false;
    bool row = false;
    uint32_t retryAt = 0;
    ConfigValues cfg;
};

} // namespace luart
