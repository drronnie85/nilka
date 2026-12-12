#include "shell.h"

#include <stdio.h>
#include <string.h>

#include <nilka.h>

#include "commands.h"
#include "jobs.h"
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

Shell::Shell(Output& out) : out(&out), termOut(&out) {
    env["HOME"] = nilka::fs::HOME;
    env["PATH"] = "/home/bin:/sd/bin:/flash/bin";
    env["USER"] = "root";
    env["SHELL"] = "sh";
}

void Shell::setInput(std::function<int(uint8_t*, size_t)> raw) {
    rawInput = std::move(raw);
    interrupted = [this] {
        const uint32_t now = nilka::os::millis();
        if (now - inPeek >= 50) {
            inPeek = now;
            pumpInput();
        }
        return inIntr || inGone;
    };
}

void Shell::pumpInput() {
    if (!rawInput || inGone)
        return;
    uint8_t b[64];
    const int n = rawInput(b, sizeof(b));
    if (n < 0) {
        inGone = true;
        return;
    }
    for (int i = 0; i < n; i++) {
        if (b[i] == 0x03)
            inIntr = true;
        else if (inBuf.size() < 4096)
            inBuf += char(b[i]);
    }
}

int Shell::readByte(int timeoutMs) {
    const uint32_t start = nilka::os::millis();
    for (;;) {
        if (inIntr || inGone)
            return -2;
        while (!inBuf.empty()) {
            const uint8_t c = uint8_t(inBuf[0]);
            inBuf.erase(0, 1);
            // Enter: CR LF / CR NUL (telnet) / LF (монітор порту) — один '\r'; LF від Enter, яким запустили команду, — пропустити
            if (c == '\n' || c == 0) {
                const bool skip = inLastCr || nilka::os::millis() - inStart < 150;
                inLastCr = false;
                if (skip)
                    continue;
                return '\r';
            }
            inLastCr = c == '\r';
            return c;
        }
        pumpInput();
        if (!inBuf.empty() || inIntr || inGone)
            continue;
        if (timeoutMs >= 0 && nilka::os::millis() - start >= uint32_t(timeoutMs))
            return -1;
        nilka::os::sleepMs(10);
    }
}

void Shell::resetInput() {
    inBuf.clear();
    inIntr = false;
    inLastCr = true; // Enter, яким запущено наступну команду, — CR (LF/NUL після нього — пропустити)
    inStart = nilka::os::millis();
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
        } else if (c == '$' && i + 1 < line.size() && line[i + 1] == '?') {
            r += std::to_string(status);
            i++;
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

class NullOutput : public Output {
public:
    void write(const char*, size_t) override {
    }
};

// Вивід у рядок (між командами конвеєра); понад 4 МБ — відкидається
class StringOutput : public Output {
public:
    void write(const char* s, size_t n) override {
        if (data.size() + n <= 4 * 1024 * 1024)
            data.append(s, n);
    }
    std::string data;
};

// Частина рядка до оператора: ';' (або кінець), '&' — фоном, 'A' — &&, 'O' — ||
struct Part {
    std::string text;
    char op;
};

// Розбити за ; && || & (поза лапками і не після \); '|' лишається для runPipeline
std::vector<Part> splitList(const std::string& line) {
    std::vector<Part> parts;
    std::string cur;
    char quote = 0;
    for (size_t i = 0; i < line.size(); i++) {
        const char c = line[i];
        if (quote) {
            if (c == quote) {
                quote = 0;
            } else if (c == '\\' && quote == '"' && i + 1 < line.size()) {
                cur += c;
                cur += line[++i];
                continue;
            }
            cur += c;
            continue;
        }
        if (c == '\\' && i + 1 < line.size()) {
            cur += c;
            cur += line[++i];
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            cur += c;
            continue;
        }
        if (c == '#' && (cur.empty() || cur.back() == ' ' || cur.back() == '\t')) // коментар
            break;
        char op = 0;
        if (c == ';') {
            op = ';';
        } else if (c == '&' && i + 1 < line.size() && line[i + 1] == '&') {
            op = 'A';
            i++;
        } else if (c == '|' && i + 1 < line.size() && line[i + 1] == '|') {
            op = 'O';
            i++;
        } else if (c == '&' && !(i > 0 && line[i - 1] == '>') && !(i + 1 < line.size() && line[i + 1] == '>')) {
            op = '&'; // не 2>&1
        }
        if (op) {
            parts.push_back({cur, op});
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (cur.find_first_not_of(" \t") != std::string::npos)
        parts.push_back({cur, ';'});
    return parts;
}

// Розбити конвеєр за '|' (поза лапками)
std::vector<std::string> splitPipe(const std::string& text) {
    std::vector<std::string> st;
    std::string cur;
    char quote = 0;
    for (size_t i = 0; i < text.size(); i++) {
        const char c = text[i];
        if (quote) {
            if (c == quote) {
                quote = 0;
            } else if (c == '\\' && quote == '"' && i + 1 < text.size()) {
                cur += c;
                cur += text[++i];
                continue;
            }
        } else if (c == '\\' && i + 1 < text.size()) {
            cur += c;
            cur += text[++i];
            continue;
        } else if (c == '\'' || c == '"') {
            quote = c;
        } else if (c == '|') {
            st.push_back(cur);
            cur.clear();
            continue;
        }
        cur += c;
    }
    st.push_back(cur);
    return st;
}

bool blank(const std::string& s) {
    return s.find_first_not_of(" \t") == std::string::npos;
}

} // namespace

void Shell::ErrOutput::write(const char* s, size_t n) {
    if (sh->status == 0)
        sh->status = 1;
    (sh->errTo ? sh->errTo : sh->termOut)->write(s, n);
}

Output& Shell::err() {
    return errOut;
}

void Shell::fail(const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (status == 0)
        status = 1;
    if (n > 0)
        (errTo ? errTo : termOut)->write(buf, size_t(n) < sizeof(buf) ? size_t(n) : sizeof(buf) - 1);
}

bool Shell::readLine(std::string& line) {
    line.clear();
    if (!interactive())
        return false;
    for (;;) {
        const int c = readByte(-1);
        if (c == -2)
            return false;
        if (c == '\r') {
            termOut->print("\n");
            return true;
        }
        if (c == 4 && line.empty()) {
            termOut->print("\n");
            return false;
        }
        if (c == 127 || c == 8) {
            if (!line.empty()) {
                size_t i = line.size() - 1;
                while (i > 0 && (uint8_t(line[i]) & 0xC0) == 0x80)
                    i--;
                line.erase(i);
                termOut->print("\b \b");
            }
        } else if (c == 27) { // ESC-послідовність (стрілки) — пропустити
            int k = readByte(30);
            if (k == '[' || k == 'O')
                while ((k = readByte(30)) >= 0 && (k < 0x40 || k > 0x7E))
                    ;
        } else if (c >= 32) {
            line += char(c);
            const char ch = char(c);
            termOut->write(&ch, 1);
        }
    }
}

bool Shell::exec(const std::string& line) {
    if (mode) {
        auto m = mode; // копія: mode може скинути сам себе
        if (!m(line))
            mode = nullptr;
        return !quit;
    }
    runList(line);
    return !quit;
}

void Shell::runLine(const std::string& line) {
    runList(line);
}

void Shell::runList(const std::string& line) {
    char prev = ';';
    for (const Part& p : splitList(line)) {
        const bool skip = (prev == 'A' && status != 0) || (prev == 'O' && status == 0);
        prev = p.op;
        if (skip || blank(p.text))
            continue;
        if (p.op == '&') {
            const int pid = jobs::start(p.text, cwd, env);
            if (pid)
                termOut->printf("[%d]\n", pid);
            status = pid ? 0 : 1;
        } else {
            runPipeline(p.text);
        }
        if (quit || (interrupted && interrupted()))
            break;
    }
}

void Shell::runPipeline(const std::string& text) {
    const std::vector<std::string> stages = splitPipe(text);
    if (stages.size() == 1)
        return runSimple(stages[0], in, out, true);
    std::string buf[2];
    const std::string* input = in;
    for (size_t i = 0; i < stages.size(); i++) {
        const bool last = i + 1 == stages.size();
        if (blank(stages[i])) {
            fail("sh: syntax error near '|'\n");
            return;
        }
        if (last) {
            runSimple(stages[i], input, out, true);
        } else {
            StringOutput so;
            runSimple(stages[i], input, &so, false);
            buf[i & 1] = std::move(so.data);
            input = &buf[i & 1];
        }
        if (interrupted && interrupted())
            break;
    }
}

void Shell::runSimple(const std::string& text, const std::string* input, Output* target, bool last) {
    Args args = split(expand(text));
    if (args.empty())
        return;
    // NAME=VALUE — змінна оболонки
    if (args.size() == 1) {
        const size_t eq = args[0].find('=');
        if (eq != std::string::npos && eq > 0) {
            bool ok = true;
            for (size_t i = 0; i < eq; i++)
                ok = ok && nameChar(args[0][i], i == 0);
            if (ok) {
                env[args[0].substr(0, eq)] = args[0].substr(eq + 1);
                status = 0;
                return;
            }
        }
    }

    // Перенаправлення: > >> < 2> 2>> 2>&1 (і злитно: >file, 2>/dev/null)
    FILE* outFile = nullptr;
    FILE* errFile = nullptr;
    NullOutput nullOut;
    std::string inData;
    bool haveIn = false, errToOut = false, outNull = false, errNull = false;
    status = 0;
    for (size_t i = 0; i < args.size();) {
        const std::string& t = args[i];
        static const char* const ops[] = {"2>>", "2>&1", "2>", ">>", ">", "<"};
        const char* op = nullptr;
        for (const char* o : ops)
            if (t.compare(0, strlen(o), o) == 0) {
                op = o;
                break;
            }
        if (!op) {
            i++;
            continue;
        }
        if (!strcmp(op, "2>&1")) {
            errToOut = true;
            args.erase(args.begin() + long(i));
            continue;
        }
        std::string file = t.substr(strlen(op));
        size_t n = 1;
        if (file.empty()) {
            if (i + 1 >= args.size()) {
                fail("sh: missing file after %s\n", op);
                return;
            }
            file = args[i + 1];
            n = 2;
        }
        args.erase(args.begin() + long(i), args.begin() + long(i + n));
        const bool isNull = file == "/dev/null";
        const std::string path = resolve(file);
        if (!strcmp(op, "<")) {
            haveIn = true;
            inData.clear();
            if (!isNull) {
                FILE* f = nilka::fs::open(path, "rb");
                if (!f) {
                    fail("sh: %s: can't open\n", file.c_str());
                    return;
                }
                char b[512];
                size_t k;
                while ((k = fread(b, 1, sizeof(b), f)) > 0)
                    inData.append(b, k);
                fclose(f);
            }
            continue;
        }
        const bool append = !strcmp(op, ">>") || !strcmp(op, "2>>");
        const bool isErr = op[0] == '2';
        FILE*& slot = isErr ? errFile : outFile;
        if (slot)
            fclose(slot);
        slot = nullptr;
        (isErr ? errNull : outNull) = isNull;
        if (!isNull) {
            slot = nilka::fs::open(path, append ? "ab" : "wb");
            if (!slot) {
                if (outFile)
                    fclose(outFile);
                if (errFile)
                    fclose(errFile);
                fail("sh: can't open %s\n", path.c_str());
                return;
            }
        }
    }
    if (args.empty()) {
        if (outFile)
            fclose(outFile);
        if (errFile)
            fclose(errFile);
        return;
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

    FileOutput fo(outFile), fe(errFile);
    Output* target2 = outNull ? static_cast<Output*>(&nullOut) : outFile ? static_cast<Output*>(&fo) : target;
    Output* savedOut = out;
    Output* savedErr = errTo;
    const std::string* savedIn = in;
    const bool savedPiped = piped;
    const std::string savedName = cmdName;
    out = target2;
    in = haveIn ? &inData : input;
    piped = target2 != termOut;
    if (errNull)
        errTo = &nullOut;
    else if (errFile)
        errTo = &fe;
    else if (errToOut)
        errTo = target2;
    cmdName = run[0];
    if (!cmd) {
        fail("sh: %s: not found\n", args[0].c_str());
        status = 127;
    } else {
        cmd->fn(*this, run);
    }
    out = savedOut;
    errTo = savedErr;
    in = savedIn;
    piped = savedPiped;
    cmdName = savedName;
    (void)last;
    if (outFile)
        fclose(outFile);
    if (errFile)
        fclose(errFile);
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
