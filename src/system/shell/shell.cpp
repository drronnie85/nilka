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

Shell::Shell(Output& out) : out(&out) {
    env["HOME"] = nilka::fs::HOME;
    env["PATH"] = "/home/bin:/sd/bin:/flash/bin";
    env["USER"] = "root";
    env["SHELL"] = "sh";
}

std::string Shell::getenv(const std::string& name) const {
    if (name == "PWD")
        return cwd;
    const auto it = env.find(name);
    return it == env.end() ? std::string() : it->second;
}

static bool nameChar(char c, bool first) {
    return c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (!first && c >= '0' && c <= '9');
}

std::string Shell::expand(const std::string& line) const {
    std::string r;
    char quote = 0;
    for (size_t i = 0; i < line.size(); i++) {
        const char c = line[i];
        if (quote == '\'') {
            if (c == '\'')
                quote = 0;
            r += c;
        } else if (c == '\\' && i + 1 < line.size()) {
            r += c;
            r += line[++i]; // \$ — лишається для split
        } else if (c == '\'' && !quote) {
            quote = c;
            r += c;
        } else if (c == '"') {
            quote = quote ? 0 : c;
            r += c;
        } else if (c == '$' && i + 1 < line.size() && line[i + 1] == '{') {
            const size_t e = line.find('}', i + 2);
            if (e == std::string::npos) {
                r += c;
                continue;
            }
            r += getenv(line.substr(i + 2, e - i - 2));
            i = e;
        } else if (c == '$' && i + 1 < line.size() && nameChar(line[i + 1], true)) {
            size_t e = i + 1;
            while (e < line.size() && nameChar(line[e], false))
                e++;
            r += getenv(line.substr(i + 1, e - i - 1));
            i = e - 1;
        } else {
            r += c;
        }
    }
    return r;
}

std::string Shell::which(const std::string& name) const {
    nilka::fs::Entry e;
    if (name.empty())
        return "";
    if (name.find('/') != std::string::npos) {
        const std::string p = resolve(name);
        return nilka::fs::stat(p, e) && !e.dir ? p : "";
    }
    const std::string path = getenv("PATH");
    size_t from = 0;
    while (from <= path.size()) {
        size_t c = path.find(':', from);
        if (c == std::string::npos)
            c = path.size();
        const std::string dir = path.substr(from, c - from);
        from = c + 1;
        if (dir.empty())
            continue;
        for (const char* ext : {"", ".sh", ".lua"}) {
            const std::string p = resolve(dir + "/" + name + ext);
            if (nilka::fs::stat(p, e) && !e.dir)
                return p;
        }
    }
    return "";
}

void Shell::profile() {
    nilka::fs::Entry e;
    for (const std::string& p : {std::string("/etc/profile"), getenv("HOME") + "/.profile"})
        if (nilka::fs::stat(p, e) && !e.dir)
            runScript(p, {p}, false);
}

std::string Shell::prompt() const {
    if (mode)
        return modePrompt;
    return std::string(NILKA_OS_NAME) + ":" + cwd + "$ ";
}

void Shell::banner() {
    out->printf("%s %s on %s. Type 'help'.\n", NILKA_OS_NAME, nilkaVersion(), NILKA_BOARD_TITLE);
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
    Args args = split(expand(line));
    if (args.empty())
        return !quit;
    // NAME=VALUE — змінна оболонки
    if (args.size() == 1) {
        const size_t eq = args[0].find('=');
        if (eq != std::string::npos && eq > 0) {
            bool ok = true;
            for (size_t i = 0; i < eq; i++)
                ok = ok && nameChar(args[0][i], i == 0);
            if (ok) {
                env[args[0].substr(0, eq)] = args[0].substr(eq + 1);
                return !quit;
            }
        }
    }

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
    // Не команда — файл: x.sh / ./x.sh — скрипт, x.lua — Lua; ім'я без '/' — пошук у PATH
    Args fileArgs;
    if (!cmd) {
        std::string file;
        nilka::fs::Entry e;
        if (args[0].find('/') == std::string::npos && nilka::fs::stat(resolve(args[0]), e) && !e.dir &&
            (args[0].size() > 3 && (args[0].compare(args[0].size() - 3, 3, ".sh") == 0 ||
                                    (args[0].size() > 4 && args[0].compare(args[0].size() - 4, 4, ".lua") == 0))))
            file = resolve(args[0]); // x.sh у поточній папці — як раніше
        else
            file = which(args[0]);
        if (!file.empty()) {
            const bool lua = file.size() > 4 && file.compare(file.size() - 4, 4, ".lua") == 0;
            fileArgs = args;
            fileArgs[0] = file;
            fileArgs.insert(fileArgs.begin(), lua ? "lua" : "sh");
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
    const auto savedEnv = env;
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
    if (subshell) {
        cwd = savedCwd;
        env = savedEnv; // sh — змінні не виходять назовні (як підоболонка)
    }
    quit = false; // exit у скрипті (і в source) завершує скрипт, не сесію
    return true;
}

} // namespace shell
