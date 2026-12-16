#pragma once
// Термінал поверх Shell, незалежний від транспорту (telnet, COM-порт): посимвольне введення з редагуванням рядка.
// Клавіші (ESC [ x і ESC O x — обидва режими курсора; ESC [ n ~):
//   ←→ — курсор (по символах UTF-8), Home/End і ^A/^E, Backspace, Del, ^U — стерти до початку, ^K — до кінця,
//   ^W — слово ліворуч, ↑↓ — історія, Tab — доповнення (команда — перше слово, далі шляхи; кілька — спільна
//   частина, нема що додати — список варіантів), ^C — скинути рядок, ^D — вийти з REPL / завершити сесію, ^L — clear.
// Ехо робить термінал (клієнт telnet — у режимі без локального ехо; монітор COM-порту — теж).
// Керування задачами: кожна команда — окремий таск "cmd"; поки вона на передньому плані, байти йдуть їй (readByte),
// ^Z — зупинити й повернути запрошення (задача тримає свою Shell, термінал бере копію: cwd, змінні, функції),
// `fg [%N]`, `bg [%N]`, `cmd &` — у фоні з виводом у термінал, `jobs`. Сеанс закрили — його задачі перериваються
// (як SIGHUP; `nohup` — ні). Транспорт кличе poll() кожні ~20 мс і key() на кожен байт.
#include <stdint.h>
#include <time.h>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "shell.h"

namespace shell {

class Terminal {
public:
    // autoLogin: "" — вхід (login: / Password:, users::check); інакше — одразу від імені цього користувача (консоль).
    // name — для логу і who ("telnet 1.2.3.4")
    Terminal(Output& out, std::string autoLogin, std::string name);
    ~Terminal(); // прибирає сеанс з таблиці процесів, перериває задачі

    void start(); // банер і перше запрошення
    void key(uint8_t c); // один байт від користувача
    void poll(); // завершення задач, повідомлення (wall)
    // Розмір вікна від транспорту (telnet NAWS): $COLUMNS/$LINES оболонки; команді на передньому плані — у ввід
    // послідовність ESC [ 8 ; рядки ; стовпці t (Lua term.getkey -> "resize")
    // force — і коли розмір той самий (screen: програмі час перемалюватись)
    void resize(int cols, int rows, bool force = false);
    bool alive() const {
        return alive_ && !(sessSig->load() & 2); // kill сеансу (ps) — закрити
    }
    bool busy() const { // команда на передньому плані (тайм-аут бездіяльності не рахувати)
        return fg != nullptr;
    }
    Shell& shell() {
        return *sh;
    }

    struct Job;
    struct Table;
    class TermOut;
    struct Session { // для who / wall
        std::string user;
        std::string name;
        uint32_t since; // os::millis входу
        time_t loginTime; // 0 — час не синхронізовано
    };
    static std::vector<Session> sessions();
    static int wall(const std::string& from, const std::string& text); // -> скільком надіслано

private:
    enum class Esc { None, Esc, Csi, Ss3 };

    void startJob(const std::string& l, bool background);
    bool jobControl(const std::string& l); // fg / bg — true, якщо рядок оброблено
    void stopForeground(); // ^Z
    void finishJobs();
    std::shared_ptr<Shell> cloneShell();
    void registerSession(); // після входу — видно в who, отримує wall
    void loggedIn(const std::string& user); // від імені user: uid, env, домашня папка, profile, історія

    void promptNow();
    void applySize(); // COLUMNS/LINES у env оболонки (лише коли команда не виконується — env читає її таск)
    void submit();
    void historyStep(int dir);
    void loadHistory(); // після входу: останні рядки файлу історії; задовгий файл — обрізати
    void appendHistory(const std::string& l);
    void escape(char final, int param);
    void insert(const std::string& s);
    void eraseRange(size_t from, size_t to); // байти [from, to) рядка, курсор — на from
    void moveTo(size_t pos);
    void replaceLine(const std::string& s);
    void complete();
    void redraw(); // запрошення й рядок заново (після списку варіантів)
    size_t prevChar(size_t pos) const;
    size_t nextChar(size_t pos) const;

    std::shared_ptr<TermOut> tout; // вивід задач: після закриття сеансу — нікуди
    Output& out;
    std::shared_ptr<Shell> sh;
    std::shared_ptr<std::atomic<int>> sessSig = std::make_shared<std::atomic<int>>(0); // 2 — kill сеансу
    std::shared_ptr<Table> table;
    std::shared_ptr<Job> fg;
    std::atomic<bool> redrawReq{false};
    uint32_t since = 0;
    time_t loginTime = 0;
    std::string autoLogin;
    std::string loginUser; // введене ім'я (етап пароля)
    std::string name;
    int pid = 0; // у таблиці процесів (після start)
    int cols = 0, rows = 0; // розмір вікна (0 — невідомий)
    std::string line;
    size_t cur = 0; // курсор (байт у line, на межі символу)
    std::string utf8; // незавершений символ UTF-8
    size_t utf8Need = 0;
    int escParam = 0;
    std::deque<std::string> history;
    int histPos = -1;
    // ^R — пошук в історії: рядок запиту, позиція збігу (індекс у history, -1 — нема)
    bool searching = false;
    std::string searchQuery;
    int searchHit = -1;
    void searchKey(uint8_t c);
    void searchFind(int from);
    void searchShow();
    void searchEnd(bool accept);
    // !! !n !-n !$ !prefix -> рядок; false — подію не знайдено (err)
    bool expandHistory(const std::string& in, std::string& outLine, std::string& err) const;
    Esc esc = Esc::None;
    bool lastCr = false;
    enum class Login { None, User, Password };
    Login login = Login::None;
    bool alive_ = true;
    int tries = 0;
};

} // namespace shell
