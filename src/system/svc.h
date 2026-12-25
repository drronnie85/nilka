#pragma once
// Сервіси (як systemd / init.d): одна таблиця для вбудованих (wifi, telnet, ftp, web, cron, syslogd) і Lua-сервісів.
// Lua-сервіс — скрипт, що працює у фоні у своєму таску (стек 24 КБ у PSRAM), описаний файлом /etc/services.d/NAME:
//     exec=/sd/lua/clock.lua      # що запускати
//     enabled=yes                 # запускати при старті системи
//     restart=on-failure          # no | on-failure | always — перезапуск (пауза 5..60 с, подвоюється)
//     desc=Годинник у статусбарі  # опис (за замовчуванням — @desc / @name маніфесту)
// start/stop — зараз; enable/disable — при старті (для вбудованих — одне й те саме, як і раніше).
// Зупинка Lua-сервісу м'яка: service.stopping() стає true, sys.sleep прокидається, цикл nilka.update завершується,
// викликається service.on_stop(); не завершився за 5 с — переривання (state однаково зберігається).
// print і помилки — у системний лог з префіксом "[NAME] " (service NAME log, dmesg).
#include <stdint.h>

#include <string>
#include <vector>

namespace svc {

constexpr const char* DIR = "/etc/services.d";

enum class State { Stopped, Running, Stopping, Waiting, Finished, Failed };
const char* stateName(State s); // англійською (ui::tr): stopped running stopping restarting finished failed

struct Info {
    std::string name;
    std::string desc;
    std::string status; // рядок стану: вбудований — свій (адреса...), Lua — service.set_status() або стан
    bool builtin = false;
    bool enabled = false; // вбудований — увімкнено; Lua — автозапуск
    bool canStop = true; // syslogd — ні
    // Лише Lua
    std::string script;
    std::string args; // аргументи з exec= (рядком)
    std::string restart; // no | on-failure | always
    std::string user; // від чийого імені (user=, за замовчуванням root)
    bool screen = false; // screen=yes — показує на екрані
    bool mic = false; // mic=yes — може слухати мікрофон
    std::vector<std::string> provides; // @provides скрипта: які дані в status (дозволи, system/perm)
    State state = State::Stopped;
    uint32_t since = 0; // os::millis() останньої зміни стану
    int restarts = 0;
    int pid = 0; // у procs (0 — не працює)
    bool running() const {
        return builtin ? enabled : state == State::Running || state == State::Stopping;
    }
};

void begin(); // прочитати DIR, запустити ввімкнені Lua-сервіси
void reload(); // перечитати DIR (нові/прибрані файли; запущені не зупиняються)

std::vector<Info> list(); // вбудовані, потім Lua за іменем
bool get(const std::string& name, Info& out);

// false + err — немає сервісу / не можна. stop для Lua повертає одразу (зупинка асинхронна; waitStopped — дочекатись)
bool start(const std::string& name, std::string* err = nullptr);
bool stop(const std::string& name, std::string* err = nullptr);
bool restart(const std::string& name, std::string* err = nullptr);
bool setEnabled(const std::string& name, bool on, std::string* err = nullptr); // Lua: автозапуск + start/stop
bool waitStopped(const std::string& name, uint32_t timeoutMs);

// Новий Lua-сервіс зі скрипта (ім'я — з імені файлу, зайняте — NAME-2...), увімкнений і запущений. Повертає ім'я ("" — ні)
std::string add(const std::string& script, const std::string& name = "", std::string* err = nullptr);
// Те саме з параметрами (пакети: pkg.service)
struct AddOptions {
    std::vector<std::string> args; // аргументи скрипта (exec=скрипт арг...)
    std::string restart = "no";
    std::string desc;
    std::string user = "root"; // від чийого імені працює (users)
    bool screen = false; // може показувати на екрані (полотно, ui.*; діалоги — з "[ім'я]" у заголовку)
    bool mic = false; // може слухати мікрофон
    bool enabled = true; // автозапуск
    bool start = true; // запустити одразу (якщо enabled)
    bool replace = false; // сервіс з таким іменем уже є — перезаписати (інакше NAME-2)
};
std::string add(const std::string& script, const std::string& name, std::string* err, const AddOptions& o);
bool remove(const std::string& name, std::string* err = nullptr); // зупинити й видалити файл опису
bool setBoot(const std::string& name, bool on, std::string* err = nullptr); // лише автозапуск Lua (без start/stop)
bool setRestart(const std::string& name, const std::string& policy, std::string* err = nullptr);
std::string serviceFor(const std::string& script); // ім'я Lua-сервісу з цим скриптом ("" — немає)
// Скрипти сервісів користувача service. Їхні налаштування, стан і дані — спільні для пристрою (/var/lib/service/appdata),
// хоч би хто відкрив застосунок: інакше сервіс не бачив би того, що змінили на екрані
std::vector<std::string> commonScripts();
bool common(const std::string& script);

std::vector<std::string> runningLua(); // імена працюючих Lua-сервісів (Lua service.list(), як у Keira)

} // namespace svc
