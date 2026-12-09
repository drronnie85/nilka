#include "shell.h"

#include <stdio.h>
#include <string.h>

#include <nilka.h>

#include "commands.h"
#include "system/version.h"

namespace shell {

void Output::print(const char* s) {
    write(s, strlen(s));
}

void Output::printf(const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0)
        write(buf, size_t(n) < sizeof(buf) ? size_t(n) : sizeof(buf) - 1);
}

Args split(const std::string& line) {
    Args out;
    std::string cur;
    bool any = false;
    char quote = 0;
    for (size_t i = 0; i < line.size(); i++) {
        const char c = line[i];
        if (quote) {
            if (c == quote)
                quote = 0;
            else if (c == '\\' && quote == '"' && i + 1 < line.size())
                cur += line[++i];
            else
                cur += c;
        } else if (c == '"' || c == '\'') {
            quote = c;
            any = true;
        } else if (c == '\\' && i + 1 < line.size()) {
            cur += line[++i];
            any = true;
        } else if (c == ' ' || c == '\t') {
            if (any || !cur.empty())
                out.push_back(cur);
            cur.clear();
            any = false;
        } else {
            cur += c;
        }
    }
    if (any || !cur.empty())
        out.push_back(cur);
    return out;
}

std::string resolvePath(const std::string& cwd, const std::string& path) {
    const std::string full = (!path.empty() && path[0] == '/') ? path : cwd + "/" + path;
    std::vector<std::string> parts;
    size_t i = 0;
    while (i <= full.size()) {
        const size_t j = full.find('/', i);
        const std::string seg = full.substr(i, j == std::string::npos ? std::string::npos : j - i);
        if (seg == "..") {
            if (!parts.empty())
                parts.pop_back();
        } else if (!seg.empty() && seg != ".") {
            parts.push_back(seg);
        }
        if (j == std::string::npos)
            break;
        i = j + 1;
    }
    std::string r;
    for (auto& p : parts)
        r += "/" + p;
    return r.empty() ? "/" : r;
}

std::string Shell::prompt() const {
    if (mode)
        return modePrompt;
    return std::string(NILKA_OS_NAME) + ":" + cwd + "$ ";
}

void Shell::banner() {
    out->printf("%s %s on %s. Type 'help'.\n", NILKA_OS_NAME, NILKA_OS_VERSION, NILKA_BOARD_TITLE);
}

namespace {

// Вивід у файл (для > і >>)
class FileOutput : public Output {
public:
    explicit FileOutput(FILE* f) : f(f) {
    }
    void write(const char* s, size_t n) override {
        fwrite(s, 1, n, f);
    }

private:
    FILE* f;
};

} // namespace

bool Shell::exec(const std::string& line) {
    if (mode) {
        auto m = mode; // копія: mode може скинути сам себе
        if (!m(line))
            mode = nullptr;
        return !quit;
    }
    Args args = split(line);
    if (args.empty())
        return !quit;

    // Перенаправлення виводу
    FILE* redirect = nullptr;
    for (size_t i = 0; i < args.size(); i++) {
        if (args[i] == ">" || args[i] == ">>") {
            if (i + 1 >= args.size()) {
                out->print("sh: missing file after redirect\n");
                return true;
            }
            const std::string path = resolve(args[i + 1]);
            redirect = nilka::fs::open(path, args[i] == ">" ? "wb" : "ab");
            if (!redirect) {
                out->printf("sh: can't open %s\n", path.c_str());
                return true;
            }
            args.erase(args.begin() + i, args.begin() + i + 2);
            break;
        }
    }

    const Command* cmd = findCommand(args[0]);
    if (!cmd) {
        out->printf("sh: %s: not found\n", args[0].c_str());
    } else if (redirect) {
        FileOutput fo(redirect);
        Output* saved = out;
        out = &fo;
        cmd->fn(*this, args);
        out = saved;
    } else {
        cmd->fn(*this, args);
    }
    if (redirect)
        fclose(redirect);
    return !quit;
}

} // namespace shell
