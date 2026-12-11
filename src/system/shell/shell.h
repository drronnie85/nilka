#pragma once
// Командна оболонка в стилі busybox: незалежна від транспорту (telnet, згодом — serial).
// Транспорт дає Output і подає готові рядки в exec(). Команди — commands.cpp.
//
// Шляхи: віртуальний корінь "/" з точками монтування /flash і /sd; відносні — від cwd.
// Перенаправлення: cmd ... > file, cmd ... >> file.
#include <stdarg.h>
#include <stddef.h>

#include <functional>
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
    explicit Shell(Output& out) : out(&out) {
    }

    // Виконати рядок. false — сесію треба завершити (exit).
    bool exec(const std::string& line);
    std::string prompt() const;
    void banner();

    // Для команд
    Output& o() {
        return *out;
    }
    std::string resolve(const std::string& path) const {
        return resolvePath(cwd, path);
    }
    std::string cwd = "/";
    bool quit = false;

    // Транспорт: чи натиснули ^C (для довгих команд і Lua). Може бути порожнім.
    std::function<bool()> interrupted;

    // Режим (REPL Lua): рядки йдуть у mode замість команд; mode повертає false — вийти з режиму
    std::function<bool(const std::string&)> mode;
    std::string modePrompt;

    // Скрипт: кожен рядок — exec (коментарі #, $0..$9 $# $@). subshell — cd не виходить за межі скрипта (sh),
    // інакше — як source. exit завершує лише скрипт. false — файл не відкрито.
    bool runScript(const std::string& path, const Args& args, bool subshell);
    int depth = 0; // вкладеність скриптів

private:
    Output* out;
};

// Розбити рядок на слова (лапки "..." і '...', \ екранує)
Args split(const std::string& line);

} // namespace shell
