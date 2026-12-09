#pragma once
// Командна оболонка в стилі busybox: незалежна від транспорту (telnet, згодом — serial).
// Транспорт дає Output і подає готові рядки в exec(). Команди — commands.cpp.
//
// Шляхи: віртуальний корінь "/" з точками монтування /flash і /sd; відносні — від cwd.
// Перенаправлення: cmd ... > file, cmd ... >> file.
#include <stdarg.h>
#include <stddef.h>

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
    std::string resolve(const std::string& path) const; // абсолютний нормалізований шлях
    std::string cwd = "/";
    bool quit = false;

private:
    Output* out;
};

// Розбити рядок на слова (лапки "..." і '...', \ екранує)
Args split(const std::string& line);

} // namespace shell
