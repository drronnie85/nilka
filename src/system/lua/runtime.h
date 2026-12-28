#pragma once
// Lua 5.4 для nilka: VM з пам'яттю в PSRAM, print -> shell::Output, переривання (хук), шляхи пристрою
// (/flash, /sd, відносні від cwd) для io.open/io.lines/dofile/loadfile/os.remove/os.rename/require.
// Модулі nilka (modules.cpp): sys, fs, wifi, ui; sound.cpp: audio, buzzer, vibro. Скрипти виконуються НЕ в LVGL-таску (ui.* блокують, чекаючи UI).
//
// Помилки Lua — longjmp: у C-функціях-обгортках не тримати живих C++-об'єктів під час викликів, що можуть кинути.
#include <stdint.h>

#include <atomic>
#include <functional>
#include <memory>
#include <map>
#include <string>
#include <vector>

#include "system/shell/shell.h"

struct lua_State;
namespace ui {
struct KeepAwake;
}

namespace luart {

struct Context {
    shell::Output* out = nullptr;
    shell::Output* err = nullptr; // io.stderr (2> оболонки); nullptr — як out
    std::function<bool()> aborted; // true — перервати (^C у telnet, закриття консолі)
    std::string cwd = "/"; // для відносних шляхів
    // Змінні середовища (os.getenv, sys.env): з оболонки, що запустила скрипт; порожньо — Shell::defaultEnv(). PWD — cwd
    std::map<std::string, std::string> env;
    // Ввід з термінала (telnet, USB-COM): байт або -1 (час вийшов), -2 (^C / розрив). Порожньо — термінала немає
    // (консоль на екрані: io.read — діалог). Ставити до open().
    std::function<int(int timeoutMs)> readByte;
    bool termEcho = true; // повторювати введене (false — stdin з конвеєра)
    // stdin з конвеєра / < як є (дані й позиція; readByte читає з тієї самої позиції): io.read("a") віддає байти без змін
    std::shared_ptr<std::pair<std::string, size_t>> pipeIn;
    bool outTty = false; // stdout — термінал (не конвеєр і не файл): term.isatty(1)
    bool gui = false; // запущено з екрана (консоль, робочий стіл, Files, Settings, шпалери): Lua nilka.gui
    // Може показувати на екрані (полотно, ui.Menu, діалоги): gui, сервіс з screen=yes, `lua --screen` від root.
    // Інакше діалоги ui.* — текстом у термінал (немає термінала — nil), полотно — помилка. Lua nilka.screen
    bool screen = false;
    bool mic = false; // сервіс із mic=yes: може слухати мікрофон (решті скриптів дозвіл не потрібен)
    uint32_t lastYield = 0;
    std::string statePath; // файл state скрипта
    uint32_t lastTidy = 0; // tidy()
    std::atomic<bool> hookOff{false}; // не взводити хук (збереження state наприкінці)
    // Зупинка зсередини ОС (напр. користувач закрив полотно display) — як aborted
    std::atomic<bool> killed{false};
    bool closing = false; // close(): __gc скрипта ще працюють, але нових модулів із сокетами не створювати
    bool noMemory = false; // скрипт упав, бо забракло пам'яті
    bool exited = false; // скрипт викликав os.exit()
    uint32_t abortThrown = 0; // коли вперше кинули "interrupted": секунда на завершення в pcall (підсумок ping)
    bool interrupted = false; // ^C у терміналі: про помилку не повідомляти
    bool canExec = false; // os.exec можна: скрипт запустила оболонка
    std::string next; // os.exec(cmd): виконати після закриття стану
    int exitCode = 0; // os.exit(code): true/відсутній — 0, false — 1 (для $? оболонки)
    // Звук цього скрипта (sound.cpp): наприкінці зупиняється лише він — інші скрипти (сервіс-сирена) грають далі
    std::vector<uint32_t> voices; // голоси nilka::audio
    bool usedRtttl = false, usedBuzzer = false, usedVibro = false;
    int pid = 0; // у таблиці процесів (procs): з open() до close(); kill PID -> killed
    std::string script; // шлях запущеного файлу (runFile) — для ui.config()
    // Дозволи (system/perm): runFile дає скрипту мітку, якщо таск ще без неї. trusted — без обмежень (lua --trust);
    // userArgs — аргументи набрав сам користувач: названі в них файли доступні без дозволу files
    bool trusted = false, userArgs = false;
    int tag = 0;
    std::vector<std::string> lentPins; // піни з налаштувань пакета, чий дозвіл дали (sys.app_config): UART на них — без дозволу pins
    // Сервіс (svc): ім'я, м'яка зупинка (service.stopping(), sys.sleep прокидається), service.set_status()
    std::string service;
    std::function<bool()> stopRequested;
    std::function<void(const std::string&)> setStatus;
    std::shared_ptr<ui::KeepAwake> keepAwake; // screensaver.inhibit — для всіх вікон скрипта; close() знімає
    bool display = false; // скрипт відкривав полотно (гра) — після завершення консоль не потрібна
    // Скрипт шпалер: полотно display не відкриває застосунок; після кожного render() під ui::Lock викликається
    // wallpaper(lv_draw_buf_t* кадру, area) -> true, якщо шпалери зараз видно (інакше скрипт чекає); nullptr — полотно знищується
    // area — що змінилось у кадрі ({x1, y1, x2, y2} у координатах полотна; nullptr — усе)
    std::function<bool(void*, const int32_t* area)> wallpaper;
    bool wallpaperFull = false; // заставка: полотно на весь екран (інакше прямокутний — без смужки статусбару)
    // Віджет статусбару: полотно display — widgetW x widgetH ARGB8888 (clear() без кольору — прозоре), без застосунку;
    // render() під ui::Lock віддає кадр widget(const lv_draw_buf_t*); nullptr — полотно знищується. Цикл кадрів
    // (nilka.update/draw) веде хост статусбару — runFile лише виконує основний код (див. frame()).
    std::function<void(const void* drawBuf)> widget;
    int widgetW = 0, widgetH = 0;
};

lua_State* open(Context* ctx);
void close(lua_State* L);
// Вбудований Lua-код: як luaL_loadbuffer, але без зневаджувальних даних (на 20-30 % менший)
int loadBuiltin(lua_State* L, const char* code, size_t n, const char* name);
void tidy(lua_State* L); // полегшена: пам'яті мало — прибрати сміття (кликати перед великим у C++)
Context* context(lua_State* L);
// Віддати Lua великий власний рядок. На ESP помилка Lua — longjmp: деструктори C++ не викликаються, і коли на копію в
// Lua бракує пам'яті, рядок губився назавжди. Тут він спершу звільняється, а вже потім помилка йде далі.
void pushOwned(lua_State* L, std::string& s);

// Виконати файл/рядок; помилку (з traceback) друкує в ctx->out. os.exit() — нормальне завершення.
bool runFile(lua_State* L, const std::string& path, const std::vector<std::string>& args = {});
// Рядок команди "скрипт арг1 "арг 2"" (exec= сервісу, ярлик): слова з лапками '…' / "…".
// Якщо весь рядок — наявний файл, це шлях (з пробілами) без аргументів.
std::vector<std::string> splitArgs(const std::string& s);
void splitCommand(const std::string& line, std::string& path, std::vector<std::string>& args);
std::string joinArgs(const std::vector<std::string>& args); // назад у рядок (лапки, де треба)
// Глобальна таблиця config: значення @config з маніфесту скрипта (перечитати — після зміни налаштувань)
void setConfig(lua_State* L, const std::string& script);
// Значення @config скрипта (з типами й типовими) — у таблицю на вершині стеку
void fillConfig(lua_State* L, const std::string& script);
bool runString(lua_State* L, const std::string& code, const char* chunkName = "=(command line)");
// Віджет (Context::widget): first — nilka.init(); далі nilka.update(dt) + nilka.draw() + display.render().
// periodMs — до наступного кадру (з nilka.fps). false — помилка (надруковано) / переривання.
bool frame(lua_State* L, bool first, uint32_t dtMs, uint32_t& periodMs);
// Віджет-рядок: скрипт повернув таблицю (nilka.row) замість малювати сам. Стан після frame() — rowState()
struct RowState {
    std::string icon, name, value;
    std::string launch; // open() лише запускає цей застосунок /rom — можна одразу його
    bool visible = true, open = false, admin = false;
    bool slider = false; // повзунок: min..max крок step, значення val, одиниця unit
    int min = 0, max = 100, step = 1, val = 0;
    std::string unit;
    bool sameShape(const RowState& o) const { // те, що міняє будову меню (видимість, повзунок)
        return visible == o.visible && slider == o.slider && (!slider || (min == o.min && max == o.max && step == o.step && unit == o.unit));
    }
    bool same(const RowState& o) const {
        return sameShape(o) && icon == o.icon && name == o.name && value == o.value && open == o.open && launch == o.launch && admin == o.admin && val == o.val;
    }
};
bool isRow(lua_State* L);
bool rowState(lua_State* L, RowState& out);
// Службова прелюдії: "row_change" (з arg — значення повзунка) / "row_done"
bool rowCall(lua_State* L, const char* fn, const int* arg = nullptr);
// Кілька віджетів в одному стані (widget.cpp, лише скрипти /rom): у кожного — комірка slot зі своїми nilka, config, _,
// глобальними й полотном; модулі та require — спільні. Перед викликом — Context::widget цього віджета.
bool sharedOpen(lua_State* L, const std::string& path, int& slot);
void sharedClose(lua_State* L, int& slot);
bool sharedIsRow(lua_State* L, int slot);
bool sharedFrame(lua_State* L, int slot, const std::string& path, bool first, uint32_t dtMs, uint32_t& periodMs, RowState& row);
bool sharedCall(lua_State* L, int slot, const std::string& path, const char* fn, const int* arg = nullptr); // row_change / row_done
bool sharedTap(lua_State* L, int slot, const std::string& path, bool& has); // has — чи є nilka.tap
// Скільки мс тому користувач щось натискав на полотні (0 — тримає, UINT32_MAX — полотна немає); now — ще й віддати кадр (без PSRAM):
// на екрані лишається показане
uint32_t releaseCanvas(lua_State* L, bool now);
bool fileExists(const std::string& path);
// http.download (comm.cpp): адреса не далася — деякий час не просити; "" — чи можна зараз
void downloadFailed(const std::string& url, const std::string& error);
// Полотно display (display.cpp): із вершини стеку — поточним (false — немає) / поточне — на стек / закрити те, що на стеку
void setCanvas(lua_State* L);
void takeCanvas(lua_State* L);
void closeCanvas(lua_State* L);
// REPL: спершу як вираз ("return ..."), результати друкуються
void replLine(lua_State* L, const std::string& line);

// Шлях пристрою (абсолютний). Абсолютний поза /flash і /sd — від кореня SD, як у Keira ("/gps/x" -> "/sd/gps/x")
// Застосунок без доступу до файлу — тут і питаємо дозвіл files (відмова — звичайна помилка доступу від ФС)
std::string resolve(lua_State* L, const char* path);
std::string resolveOnly(lua_State* L, const char* path); // лише шлях, без питання
bool aborted(lua_State* L);
// Випадкове ім'я файлу: prefix + 8 символів [a-z0-9] + ext (як Path.GetRandomFileName у .NET)
std::string randomName(const char* prefix = "", const char* ext = "");
void sleep(lua_State* L, uint32_t ms); // з перевіркою переривання (кидає Lua-помилку)

// Модуль за потребою (lazy.cpp): open створює глобальну name (можна кілька — кожна своїм рядком з тим самим open)
struct Module {
    const char* name;
    void (*open)(lua_State* L);
    bool closes = false; // має __gc, що закриває сокети / порти: під час lua_close не створювати
};
void openLazy(lua_State* L); // останнім у setup: __index для _G і закрите оточення модулів
// Викликати функцію (як lua_call) у закритому оточенні: глобальні — не скрипта, __gc скрипта не виконуються
void lazyCall(lua_State* L, int nargs, int nresults);
// Таблиці на вершині стеку — поля names, які loader() (-> таблиця) створить при першому зверненні; index — її власний __index
void lazyFields(lua_State* L, const char* const* names, int (*loader)(lua_State*), int (*index)(lua_State*) = nullptr);
void protectModule(lua_State* L, const char* table); // runtime.cpp: системні дії — лише root
void guardModule(lua_State* L, const char* table); // permlua.cpp: обгортки дозволів
void openService(lua_State* L); // modules.cpp — функції таблиці service (після прелюдії)
void openProcIo(lua_State* L); // procio.cpp — io.stdout/stderr, os.execute, io.popen
void openTermIo(lua_State* L); // termlua.cpp — io.read / io.lines() з термінала
void openSystemUi(lua_State* L); // systemui.cpp — решта функцій ui
void uiFrames(lua_State* L); // settingslua.cpp — ui.frames; statusbar / desktop: віджети (таблиця — на вершині стеку)
void statusbarHost(lua_State* L);
void desktopHost(lua_State* L);
void stopSound(Context* ctx); // sound.cpp — зупинити звук, який почав цей скрипт
void openKeira(lua_State* L); // keira.cpp — lilka, math.clamp... (решта імен KeiraOS — модулі)
int keiraDisplay(lua_State* L); // keira.cpp — loader полів display (KEIRA_DISPLAY)
extern const char* const KEIRA_DISPLAY[];
void keiraAudio(lua_State* L); // keira.cpp — audio.set_volume... (таблиця audio вже є)
void openPerm(lua_State* L); // permlua.cpp — nilka.permission/request, дозволи os.execute / io.popen
// Чи є в поточного застосунку дозвіл; ще не питали — спитати (екран / термінал). Не кидає Lua-помилок
bool permit(lua_State* L, const char* name);
bool lentUart(lua_State* L, int (*fn)(lua_State*)); // extlua.cpp — ext.uart_* на пінах, позичених пакетом (Context::lentPins)
int readPath(lua_State* L); // Lua-функція (prompt [, dir]) -> шлях, набраний у терміналі (доступний без files) | nil
bool permitPath(lua_State* L, const std::string& path); // те саме для файлу (files), якщо він його вимагає
// Питання системи на екрані; check — підпис перемикача ("" — без). false — скрипт перервали
bool askOnScreen(lua_State* L, const std::string& title, const std::string& text, const std::string& check, bool& yes, bool& checked);
void openTextUi(lua_State* L); // tui.cpp — ui.* без екрана: текстом у термінал / nil; сервіс — [ім'я] у заголовку
// Скрипт може показувати на екрані (Context::screen); інакше — Lua-помилка "<fn>: graphical app — start it from the screen"
void needScreen(lua_State* L, const char* fn);

} // namespace luart
