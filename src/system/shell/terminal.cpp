#include "terminal.h"

#include <nilka.h>

namespace shell {

namespace {
constexpr size_t MAX_LINE = 256;
constexpr size_t HISTORY = 16;
constexpr int MAX_LOGIN_TRIES = 3;
} // namespace

Terminal::Terminal(Output& out, std::function<std::string()> password, std::string name)
    : out(out), sh(out), password(std::move(password)), name(std::move(name)) {
}

void Terminal::start() {
    sh.banner();
    login = password && !password().empty();
    promptNow();
}

void Terminal::promptNow() {
    out.print(login ? "Password: " : sh.prompt().c_str());
}

void Terminal::key(uint8_t c) {
    if (!alive_)
        return;
    // Стрілки: ESC [ A / B (історія), решту ESC-послідовностей ковтаємо
    if (esc == Esc::Esc) {
        esc = c == '[' ? Esc::Csi : Esc::None;
        return;
    }
    if (esc == Esc::Csi) {
        if (c >= 0x40 && c <= 0x7e) {
            esc = Esc::None;
            if (!login && (c == 'A' || c == 'B'))
                historyStep(c == 'A' ? -1 : 1);
        }
        return;
    }
    if (c == 0x1b) {
        esc = Esc::Esc;
        return;
    }

    const bool afterCr = lastCr;
    lastCr = c == '\r';
    if (c == '\r' || (c == '\n' && !afterCr)) {
        submit();
        return;
    }
    if (c == '\n' || c == 0)
        return; // \r\n або \r\0
    if (c == 0x7f || c == 0x08) {
        if (!line.empty()) {
            line.pop_back();
            if (!login)
                out.print("\b \b");
        }
        return;
    }
    if (c == 0x03) { // Ctrl-C
        line.clear();
        out.print("^C\n");
        promptNow();
        return;
    }
    if (c == 0x04 && line.empty() && sh.mode) { // Ctrl-D у REPL — вийти з нього
        sh.mode = nullptr;
        out.print("\n");
        promptNow();
        return;
    }
    if (c == 0x04 && line.empty()) { // Ctrl-D
        out.print("\n");
        alive_ = false;
        return;
    }
    if (c < 0x20 || line.size() >= MAX_LINE)
        return;
    line += char(c);
    if (!login)
        out.write(reinterpret_cast<const char*>(&c), 1);
}

void Terminal::submit() {
    out.print("\n");
    const std::string l = line;
    line.clear();
    histPos = -1;
    if (login) {
        if (l == password()) {
            login = false;
            nilka::os::log("[%s] logged in\n", name.c_str());
        } else if (++tries >= MAX_LOGIN_TRIES) {
            out.print("Login incorrect\n");
            nilka::os::log("[%s] wrong password\n", name.c_str());
            alive_ = false;
            return;
        } else {
            nilka::os::sleepMs(1000);
            out.print("Login incorrect\n");
        }
        promptNow();
        return;
    }
    if (!l.empty() && (history.empty() || history.back() != l)) {
        history.push_back(l);
        if (history.size() > HISTORY)
            history.pop_front();
    }
    if (!sh.exec(l)) {
        alive_ = false;
        return;
    }
    promptNow();
}

void Terminal::historyStep(int dir) {
    if (history.empty())
        return;
    int p = histPos < 0 ? int(history.size()) : histPos;
    p += dir;
    if (p < 0)
        p = 0;
    std::string next;
    if (p >= int(history.size())) {
        histPos = -1;
    } else {
        histPos = p;
        next = history[p];
    }
    // Стерти поточний рядок на екрані і показати новий
    for (size_t i = 0; i < line.size(); i++)
        out.print("\b \b");
    line = next;
    out.print(line);
}

} // namespace shell
