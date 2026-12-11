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
    // Не команда — файл: x.sh / ./x.sh — скрипт, x.lua — Lua
    Args fileArgs;
    if (!cmd) {
        const std::string& a0 = args[0];
        auto ends = [&a0](const char* ext) {
            const size_t n = strlen(ext);
            return a0.size() > n && a0.compare(a0.size() - n, n, ext) == 0;
        };
        nilka::fs::Entry e;
        if ((ends(".sh") || ends(".lua")) && nilka::fs::stat(resolve(a0), e) && !e.dir) {
            fileArgs = args;
            fileArgs.insert(fileArgs.begin(), ends(".sh") ? "sh" : "lua");
            cmd = findCommand(fileArgs[0]);
        }
    }
    const Args& run = fileArgs.empty() ? args : fileArgs;
    if (!cmd) {
        out->printf("sh: %s: not found\n", args[0].c_str());
    } else if (redirect) {
        FileOutput fo(redirect);
        Output* saved = out;
        out = &fo;
        cmd->fn(*this, run);
        out = saved;
    } else {
        cmd->fn(*this, run);
    }
    if (redirect)
        fclose(redirect);
    return !quit;
}

namespace {
// $0..$9, $#, $@ (\$ — сам символ)
std::string substitute(const std::string& line, const Args& args) {
    std::string r;
    for (size_t i = 0; i < line.size(); i++) {
        const char c = line[i];
        if (c == '\\' && i + 1 < line.size() && line[i + 1] == '$') {
            r += "\\$"; // split зніме екранування
            i++;
        } else if (c == '$' && i + 1 < line.size()) {
            const char n = line[i + 1];
            if (n >= '0' && n <= '9') {
                const size_t k = size_t(n - '0');
                if (k < args.size())
                    r += args[k];
                i++;
            } else if (n == '#') {
                r += std::to_string(args.empty() ? 0 : args.size() - 1);
                i++;
            } else if (n == '@') {
                for (size_t k = 1; k < args.size(); k++)
                    r += (k > 1 ? " " : "") + args[k];
                i++;
            } else {
                r += c;
            }
        } else {
            r += c;
        }
    }
    return r;
}
} // namespace

bool Shell::runScript(const std::string& path, const Args& args, bool subshell) {
    FILE* f = nilka::fs::open(path, "rb");
    if (!f)
        return false;
    if (depth >= 8) {
        fclose(f);
        out->print("sh: scripts nested too deep\n");
        return true;
    }
    depth++;
    const std::string savedCwd = cwd;
    std::string line;
    int ch;
    bool done = false;
    while (!done) {
        ch = fgetc(f);
        if (ch != EOF && ch != '\n') {
            if (ch != '\r')
                line += char(ch);
            continue;
        }
        size_t s = line.find_first_not_of(" \t");
        if (s != std::string::npos && line[s] != '#') // коментар і #!
            exec(substitute(line.substr(s), args));
        line.clear();
        if (ch == EOF || quit || (interrupted && interrupted()))
            done = true;
    }
    fclose(f);
    depth--;
    if (subshell)
        cwd = savedCwd;
    quit = false; // exit у скрипті (і в source) завершує скрипт, не сесію
    return true;
}

} // namespace shell
