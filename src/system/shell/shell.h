#pragma once
// Командна оболонка в стилі busybox: незалежна від транспорту (telnet, згодом — serial).
// Транспорт дає Output і подає готові рядки в exec(). Команди — commands.cpp.
//
// Шляхи: віртуальний корінь "/" з точками монтування /flash і /sd; відносні — від cwd.
// Конвеєри й списки: a | b, a; b, a && b, a || b, a & (фоном). Перенаправлення: > >> < 2> 2>> 2>&1, /dev/null.
// Код завершення ($?): 0 — успіх; помилки команди пишуть через fail() (у термінал, повз конвеєр) — статус 1.
// Змінні: $NAME / ${NAME} (не в '...'), NAME=VALUE, export, unset, env. PATH — де шукати команди-файли
// (NAME, NAME.sh, NAME.lua): /home/bin:/sd/bin:/flash/bin. Вхід (Terminal) — source /etc/profile і $HOME/.profile.
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace shell {

class Output {
public:
    virtual ~Output() = default;
    virtual void write(const char* s, size_t n) = 0;
    void print(const char* s);
    void print(const std::string& s) {
        write(s.data(), s.size());
    }
    void printf(const char* fmt, ...)
#ifdef __GNUC__
        __attribute__((format(printf, 2, 3)))
#endif
        ;
};

using Args = std::vector<std::string>;

// Абсолютний нормалізований шлях (cwd — для відносних; "." і ".." враховуються)
std::string resolvePath(const std::string& cwd, const std::string& path);

class Shell {
public:
    explicit Shell(Output& out);

    // Виконати рядок. false — сесію треба завершити (exit).
    bool exec(const std::string& line);
    std::string prompt() const;
    void banner();

    // Для команд: вивід (конвеєр / файл / термінал), помилки — fail() / err() (у термінал або 2> файл; статус 1)
    Output& o() {
        return *out;
    }
    Output& err();
    void fail(const char* fmt, ...)
#ifdef __GNUC__
        __attribute__((format(printf, 2, 3)))
#endif
        ;
    Output& term() { // термінал сесії (підказки, прогрес — не в конвеєр)
        return *termOut;
    }
    int status = 0; // код завершення останньої команди ($?)
    const std::string* in = nullptr; // stdin команди (конвеєр, < файл); nullptr — немає
    bool piped = false; // вивід не в термінал (конвеєр або файл)
    std::string cmdName; // ім'я поточної команди (для повідомлень)
    // Виконати рядок як частину поточної команди (xargs, find -exec): вивід — у поточний
    void runLine(const std::string& line);
    // Рядок з термінала з відлунням і Backspace; false — ^D на порожньому, ^C або немає термінала
    bool readLine(std::string& line);
    std::string resolve(const std::string& path) const {
        return resolvePath(cwd, path);
    }
    std::string cwd = "/";
    bool quit = false;

    // Транспорт: чи натиснули ^C (для довгих команд і Lua). Може бути порожнім.
    std::function<bool()> interrupted;

    // Ввід під час команди (інтерактивні програми: Lua io.read, term.getkey). Транспорт дає сирий неблокуючий
    // читач (байти даних, telnet-IAC уже прибрано; <0 — з'єднання розірвано) — setInput ставить і interrupted:
    // підглянуте не губиться, а чекає в буфері; ^C — переривання.
    void setInput(std::function<int(uint8_t*, size_t)> raw);
    bool interactive() const {
        return bool(rawInput);
    }
    // Байт від користувача: Enter — завжди '\r' (CR LF / CR NUL / LF -> один '\r'). timeoutMs < 0 — чекати без кінця.
    // -1 — час вийшов, -2 — ^C або розрив
    int readByte(int timeoutMs);
    void resetInput(); // після команди: набране наперед і ^C — відкинути

    // Режим (REPL Lua): рядки йдуть у mode замість команд; mode повертає false — вийти з режиму
    std::function<bool(const std::string&)> mode;
    std::string modePrompt;

    // Скрипт: кожен рядок — exec (коментарі #, $0..$9 $# $@). subshell — cd не виходить за межі скрипта (sh),
    // інакше — як source. exit завершує лише скрипт. false — файл не відкрито.
    bool runScript(const std::string& path, const Args& args, bool subshell);
    int depth = 0; // вкладеність скриптів

    // Змінні середовища
    std::map<std::string, std::string> env;
    std::string getenv(const std::string& name) const; // PWD — cwd; немає — ""
    std::string expand(const std::string& line) const; // $NAME, ${NAME}
    // Файл команди за PATH: NAME, NAME.sh, NAME.lua у кожній папці; з '/' — сам шлях. "" — немає
    std::string which(const std::string& name) const;
    void profile(); // /etc/profile, $HOME/.profile (source), якщо є

private:
    void pumpInput();
    void runList(const std::string& line);
    void runPipeline(const std::string& text);
    void runSimple(const std::string& text, const std::string* input, Output* target, bool last);
    Output* out;
    Output* termOut;
    Output* errTo = nullptr; // 2> файл; nullptr — термінал
    class ErrOutput : public Output {
    public:
        explicit ErrOutput(Shell* sh) : sh(sh) {
        }
        void write(const char* s, size_t n) override;

    private:
        Shell* sh;
    } errOut{this};
    std::function<int(uint8_t*, size_t)> rawInput;
    std::string inBuf;
    bool inIntr = false, inGone = false, inLastCr = false;
    uint32_t inPeek = 0, inStart = 0;
};

// Розбити рядок на слова (лапки "..." і '...', \ екранує)
Args split(const std::string& line);

} // namespace shell
