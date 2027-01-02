#pragma once
// Командна оболонка в стилі busybox: незалежна від транспорту (telnet, згодом — serial).
// Транспорт дає Output і подає готові рядки в exec(). Команди — commands.cpp.
//
// Шляхи: віртуальний корінь "/" з точками монтування /flash і /sd; відносні — від cwd.
// Конвеєри й списки: a | b, a; b, a && b, a || b, a & (фоном). Перенаправлення: > >> < 2> 2>> 2>&1, /dev/null.
// Код завершення ($?): 0 — успіх; помилки команди пишуть через fail() (у термінал, повз конвеєр) — статус 1.
// Змінні: $NAME / ${NAME} (не в '...'), NAME=VALUE, export, unset, env. PATH — де шукати команди-файли
// (NAME, NAME.sh, NAME.lua): /usr/bin (пакети), /rom/bin (вбудовані), ~/bin. Вхід (Terminal) — source /etc/profile і $HOME/.profile.
// Мова (script.cpp): if/elif/else/fi, for/while/until ... do/done, case/esac, функції f() { }, { ...; }, break/continue/
// return/shift/local, ( ... ), ! cmd; $(...) `...` $((...)), $0..$9 $# $@ $*, ${X:-y} ${#X}; маски * ? [...]; here-doc <<EOF.
// Незакінчена конструкція в терміналі — рядки збираються далі (запрошення "> ").
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <config.h>

namespace shell {

// Стек тасків, що виконують команди (PSRAM): рівень рекурсії функції з $( ) — кілька КБ.
// Глибше не заходимо, коли лишилось менше STACK_RESERVE (Shell::stackLow).
constexpr uint32_t STACK = NILKA_STACK(48 * 1024, 12 * 1024);
constexpr uint32_t STACK_RESERVE = NILKA_STACK(7 * 1024, 4 * 1024);

// Вивід у рядок (конвеєр, $(...)); понад 4 МБ — відкидається. Без PSRAM росте на чверть, а не вдвічі: на 21 КБ інакше треба
// суцільні 32 КБ, а після години роботи найбільший блок — 31-34
inline void appendOutput(std::string& data, const char* s, size_t n) {
    const size_t need = data.size() + n;
    if (need > 4 * 1024 * 1024)
        return;
    if (NILKA_LITE && need > data.capacity() && need > 4096) { // новий рядок: reserve наявного однаково подвоює
        std::string grown;
        grown.reserve(need + need / 4);
        grown.append(data);
        data.swap(grown);
    }
    data.append(s, n);
}

class Output {
public:
    virtual ~Output() = default;
    virtual void write(const char* s, size_t n) = 0;
    // Чекання повільного клієнта (ssh): Terminal кличе після write, поза своїм м'ютексом, лише з таску команди
    virtual std::function<void()> throttle() {
        return nullptr;
    }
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
struct Node; // вузол програми (script.cpp)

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
    bool outTty() { // stdout — термінал з людиною (кольори, керівні послідовності)
        return interactive() && !piped && &o() == &term();
    }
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

    // Користувач оболонки (users): команди термінала виконуються з цим uid (таск "cmd" ставить його собі).
    // Новий Shell — uid поточного таску. become — змінити (і таску, і env USER/HOME).
    int uid = 0;
    void become(int uid);
    // su / sudo -s: попередній користувач і env; exit повертає його замість кінця сеансу
    struct SuFrame {
        int uid;
        std::map<std::string, std::string> env;
    };
    std::vector<SuFrame> suStack;
    uint32_t sudoUntil = 0; // os::millis: до цього часу sudo не питає пароль (0 — питати)
    // Пароль з термінала без відлуння; false — ^C, розрив або немає термінала
    bool readPassword(const char* prompt, std::string& out);

    // Транспорт: чи натиснули ^C (для довгих команд і Lua). Може бути порожнім.
    std::function<bool()> interrupted;
    // Сигнали: 1 — перервати поточну команду (kill, ^C), 4 — зупинено (^Z: interrupted і readByte чекають, поки
    // знімуть). shared_ptr — kill може прийти, коли команда вже завершується. resetInput знімає 1.
    static constexpr int SIG_INT = 1, SIG_STOP = 4;
    std::shared_ptr<std::atomic<int>> sig = std::make_shared<std::atomic<int>>(0);
    // Задачі термінала (fg/bg): команда jobs показує їх через цей гачок (ставить Terminal)
    std::function<void(Shell&)> listJobs;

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
    // Сирий ввід (screen): усе, що натиснули, разом з ^C і ^Z — поки rawKeys, термінал їх не перехоплює. -1 — розрив або kill
    std::atomic<bool> rawKeys{false};
    int readRaw(uint8_t* b, size_t n);
    // Підглянуте (interrupted), але не прочитане командою — забрати (термінал віддає це наступному рядку)
    std::string takeInput() {
        std::string s;
        s.swap(inBuf);
        return s;
    }

    // Режим (REPL Lua): рядки йдуть у mode замість команд; mode повертає false — вийти з режиму
    std::function<bool(const std::string&)> mode;
    std::string modePrompt;

    // Скрипт: кожен рядок — exec (коментарі #, $0..$9 $# $@). subshell — cd не виходить за межі скрипта (sh),
    // інакше — як source. exit завершує лише скрипт. false — файл не відкрито.
    bool runScript(const std::string& path, const Args& args, bool subshell);
    void runText(const std::string& text, const Args& args, bool subshell); // те саме з готовим текстом (sh -c)
    int depth = 0; // вкладеність скриптів

    // Змінні середовища
    std::map<std::string, std::string> env;
    static std::map<std::string, std::string> defaultEnv(); // HOME PATH USER SHELL — нова оболонка, Lua без оболонки
    static std::string defaultPath(const std::string& home); // /rom/bin:/usr/bin:HOME/bin
    std::string getenv(const std::string& name) const; // PWD — cwd; немає — ""
    // $NAME ${NAME} $1 $# $@ $? $(...) `...` $((...)); результати підстановок екрановано для split (лапки, \)
    std::string expand(const std::string& line, bool value = false);
    Args params; // $0 $1 ... (скрипт, функція)
    std::map<std::string, std::shared_ptr<Node>> functions;
    // Виконати програму (кілька рядків, керувальні конструкції). false — синтаксична помилка (повідомлено)
    bool runProgram(const std::string& text);
    // Рядок — одна проста команда: сюди вона може покласти продовження (Lua os.exec), яке виконається, коли її кадри вже звільнили
    // стек. nullptr — не можна. Команда забирає вказівник собі
    std::string* tail = nullptr;
    bool needsMore(const std::string& text); // конструкція не закінчена (if без fi, лапки...)
    void cancelPending(); // ^C у терміналі — відкинути зібрані рядки незакінченої конструкції
    // Рядок stdin для read (у циклі while read ... done < файл — читає далі, а не з початку)
    bool readInputLine(std::string& line);
    // Файл команди за PATH: NAME, NAME.sh, NAME.lua у кожній папці; з '/' — сам шлях. "" — немає
    std::string which(const std::string& name) const;
    void profile(); // /etc/profile, $HOME/.profile, $HOME/.shrc (source), якщо є

    // alias NAME=TEXT: перше слово простої команди замінюється (\NAME — без заміни)
    std::map<std::string, std::string> aliases;
    // set -e (скрипт завершується на першій невдалій команді поза умовами if/while/&&/||), -x (друк команд), -u (помилка
    // на незаданій змінній)
    bool errexit = false, xtrace = false, nounset = false;
    std::vector<int> children; // PID команд, запущених через & (wait)
    int lastBg = 0; // $!
    int condDepth = 0; // всередині умови if/while — errexit не діє
    std::map<std::string, std::string> traps; // trap 'CMD' EXIT|INT
    void runTrap(const char* sig); // виконати й (EXIT) прибрати
    // local NAME у функції: попереднє значення (було / значення) — відновлюється на виході з функції
    std::vector<std::vector<std::pair<std::string, std::pair<bool, std::string>>>> locals;
    std::vector<std::string> dirStack; // pushd / popd
    bool isSet(const std::string& name) const; // для set -u: змінна чи спецзмінна існує
    // Файл історії команд: $HISTFILE, інакше $HOME/.sh_history; HISTFILE= (порожній) — не зберігати -> ""
    std::string historyFile() const;
    // Команда в новій оболонці (як sh -c; Lua os.execute / io.popen): cwd і env — копії (env порожній — типовий),
    // out — stdout (nullptr — у term), term — помилки, input — stdin (nullptr — немає). -> $?
    bool stackLow(); // рекурсія майже з'їла стек таску: true — помилку вже виведено, глибше не йти
    void runSub(const std::string& text); // ( ... ) і $(...): cd, змінні й exit назовні не виходять
    int prevStatus = 0; // $? перед поточною командою (exit без аргументу)
    static int runChild(const std::string& cmd, Output& term, Output* out, const std::string* input,
                        const std::string& cwd, const std::map<std::string, std::string>& env,
                        std::function<bool()> interrupted, std::function<int(int)> tty = nullptr);
    // tty — readByte батька (os.execute з термінала): дочірня програма інтерактивна (nano з lc)

private:
    friend struct Exec;
    friend void runFunction(Shell& sh, const std::shared_ptr<Node>& f, const Args& args);
    std::string pending; // незакінчена конструкція в терміналі (рядки до done/fi/...)
    int breakN = 0, continueN = 0, loopDepth = 0, funcDepth = 0;
    bool returning = false;
    bool badExpand = false; // set -u, ${X:?...}: команду не виконувати
    const std::string* cursorFor = nullptr; // readInputLine: для якого in рахується позиція
    size_t cursorPos = 0;
    bool stopping();
    void pumpInput();
    void waitStopped(); // ^Z: чекати, поки fg/bg або kill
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

// Розбити рядок на слова (лапки "..." і '...', \ екранує). wild — на кожне слово: є * ? [ поза лапками
// wild — слово з масками поза лапками; quoted — перший символ слова в лапках чи екранований ('>' '\>' — не перенаправлення)
Args split(const std::string& line, std::vector<bool>* wild = nullptr, std::vector<bool>* quoted = nullptr,
           bool whole = false); // whole — не ділити на слова, лише зняти лапки (значення змінної)

// script.cpp
size_t skipSubst(const std::string& s, size_t i); // кінець $(...) / $((...)) / `...` від i; npos — не закрита
size_t wordEnd(const std::string& s, size_t i); // кінець слова від i (пробіл, < > поза лапками й підстановками)
std::vector<std::string> splitPipeline(const std::string& text); // за | поза лапками й підстановками
Args globArgs(Shell& sh, const Args& args, const std::vector<bool>& wild); // маски -> файли (нема збігу — як є)
bool globMatch(const std::string& pattern, const std::string& s); // * ? [...]
void runFunction(Shell& sh, const std::shared_ptr<Node>& f, const Args& args);

} // namespace shell
