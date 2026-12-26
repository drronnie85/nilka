#include "shell.h"

#include <stdio.h>
#include <string.h>

#include <algorithm>

#include <nilka.h>

#include "commands.h"
#include "jobs.h"
#include "system/perm.h"
#include "system/users.h"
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

Args split(const std::string& line, std::vector<bool>* wild, std::vector<bool>* quoted, bool whole) {
    Args out;
    std::string cur;
    bool any = false, w = false, q = false;
    char quote = 0;
    auto push = [&] {
        out.push_back(cur);
        if (wild)
            wild->push_back(w);
        if (quoted)
            quoted->push_back(q);
    };
    for (size_t i = 0; i < line.size(); i++) {
        const char c = line[i];
        if (quote) {
            if (c == quote)
                quote = 0;
            else if (c == '\\' && quote == '"' && i + 1 < line.size()) {
                // у "..." \ знімається лише перед $ ` " \ ' (інакше лишається: "a\nb" -> a\nb, як у sh)
                if (!strchr("$`\"\\'", line[i + 1]))
                    cur += c;
                cur += line[++i];
            }
            else
                cur += c;
        } else if (c == '"' || c == '\'') {
            if (!any && cur.empty())
                q = true;
            quote = c;
            any = true;
        } else if (c == '\\' && i + 1 < line.size()) {
            if (!any && cur.empty())
                q = true;
            cur += line[++i];
            any = true;
        } else if (!whole && (c == ' ' || c == '\t' || c == '\n')) {
            if (any || !cur.empty())
                push();
            cur.clear();
            any = w = q = false;
        } else {
            if (c == '*' || c == '?' || c == '[')
                w = true;
            cur += c;
        }
    }
    if (any || !cur.empty())
        push();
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

std::map<std::string, std::string> Shell::defaultEnv() {
    const std::string home = users::homeOf(nilka::os::uid()), name = users::nameOf(nilka::os::uid());
    return {{"HOME", home}, {"PATH", defaultPath(home)}, {"USER", name}, {"LOGNAME", name},
            {"SHELL", "sh"}, {"TMPDIR", nilka::fs::TMP}};
}

// Вбудовані команди — першими: ні пакет (/usr/bin), ні своя програма (~/bin) не підмінить pkg чи reset, які кличе й
// інтерфейс від root
std::string Shell::defaultPath(const std::string& home) {
    return "/rom/bin:/usr/bin:" + home + "/bin";
}

Shell::Shell(Output& out) : out(&out), termOut(&out), env(defaultEnv()), uid(nilka::os::uid()) {
}

void Shell::become(int u) {
    uid = u;
    nilka::os::setUid(u);
    users::User usr;
    if (users::byUid(u, usr)) {
        env["USER"] = usr.name;
        env["LOGNAME"] = usr.name;
        env["HOME"] = usr.home;
        env["PATH"] = defaultPath(usr.home); // як secure_path у sudo: PATH попереднього користувача не успадковується
    }
}

bool Shell::readPassword(const char* prompt, std::string& pass) {
    if (!interactive())
        return false;
    termOut->print(prompt);
    pass.clear();
    for (;;) {
        const int c = readByte(-1);
        if (c < 0) {
            termOut->print("\n");
            return false;
        }
        if (c == '\r')
            break;
        if (c == 0x7f || c == 0x08) {
            if (!pass.empty())
                pass.pop_back();
        } else if (c == 0x15) { // ^U
            pass.clear();
        } else if (c >= 0x20 && pass.size() < 128) {
            pass += char(c);
        }
    }
    termOut->print("\n");
    return true;
}

void Shell::setInput(std::function<int(uint8_t*, size_t)> raw) {
    rawInput = std::move(raw);
    interrupted = [this] {
        const uint32_t now = nilka::os::millis();
        if (now - inPeek >= 50) {
            inPeek = now;
            pumpInput();
        }
        waitStopped();
        return inIntr || inGone || (sig->load() & SIG_INT) != 0;
    };
}

void Shell::waitStopped() {
    while ((sig->load() & (SIG_STOP | SIG_INT)) == SIG_STOP && !inGone)
        nilka::os::sleepMs(50);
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
        waitStopped();
        if (inIntr || inGone || (sig->load() & SIG_INT))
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

int Shell::readRaw(uint8_t* b, size_t n) {
    if (inGone || !rawInput || (sig->load() & SIG_INT))
        return -1;
    if (!inBuf.empty()) {
        n = std::min(n, inBuf.size());
        memcpy(b, inBuf.data(), n);
        inBuf.erase(0, n);
        return int(n);
    }
    const int r = rawInput(b, n);
    if (r < 0)
        inGone = true;
    return r;
}

void Shell::resetInput() {
    inBuf.clear();
    inIntr = false;
    sig->fetch_and(~1);
    inLastCr = true; // Enter, яким запущено наступну команду, — CR (LF/NUL після нього — пропустити)
    inStart = nilka::os::millis();
}

std::string Shell::getenv(const std::string& name) const {
    if (name == "PWD")
        return cwd;
    if (name == "RANDOM") {
        uint16_t r;
        nilka::crypto::random(&r, sizeof r);
        return std::to_string(r & 0x7fff);
    }
    const auto it = env.find(name);
    return it == env.end() ? std::string() : it->second;
}

bool Shell::isSet(const std::string& name) const {
    return name == "PWD" || name == "RANDOM" || env.count(name);
}

void Shell::runTrap(const char* sig) {
    const auto it = traps.find(sig);
    if (it == traps.end() || it->second.empty())
        return;
    const std::string cmd = it->second;
    if (!strcmp(sig, "EXIT"))
        traps.erase(it); // один раз
    const int st = status;
    const bool q = quit;
    quit = false;
    runProgram(cmd);
    status = st;
    quit = q;
}

static bool nameChar(char c, bool first) {
    return c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (!first && c >= '0' && c <= '9');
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
    for (const std::string& p : {std::string("/etc/profile"), getenv("HOME") + "/.profile", getenv("HOME") + "/.shrc"})
        if (perm::mayAccess(p, false) && nilka::fs::stat(p, e) && !e.dir)
            runScript(p, {p}, false);
}

std::string Shell::historyFile() const {
    const auto it = env.find("HISTFILE");
    if (it != env.end())
        return it->second;
    const std::string home = getenv("HOME");
    return home.empty() ? std::string() : home + "/.sh_history";
}

std::string Shell::prompt() const {
    if (mode)
        return modePrompt;
    if (!pending.empty())
        return "> "; // незакінчена конструкція — продовження
    // PS1: \u користувач, \h ім'я пристрою, \w папка (~ — домашня), \W остання частина, \$ — # для root, \\, \n
    const auto it = env.find("PS1");
    const std::string ps = it == env.end() ? std::string("\\u@\\h:\\w\\$ ") : it->second;
    const std::string home = getenv("HOME");
    std::string w = cwd;
    if (!home.empty() && home != "/" && (w == home || (w.compare(0, home.size(), home) == 0 && w[home.size()] == '/')))
        w = "~" + w.substr(home.size());
    std::string r;
    for (size_t i = 0; i < ps.size(); i++) {
        if (ps[i] != '\\' || i + 1 >= ps.size()) {
            r += ps[i];
            continue;
        }
        const char c = ps[++i];
        if (c == 'u')
            r += users::nameOf(uid);
        else if (c == 'h')
            r += NILKA_OS_NAME;
        else if (c == 'w')
            r += w;
        else if (c == 'W')
            r += cwd == "/" ? cwd : w == "~" ? w : cwd.substr(cwd.rfind('/') + 1);
        else if (c == '$')
            r += uid == users::ROOT_UID ? '#' : '$';
        else if (c == 'n')
            r += '\n';
        else if (c == 'e')
            r += '\x1b';
        else
            r += c; // \\ та інше
    }
    return r;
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
    // Незакінчена конструкція (if ... без fi, лапки, here-doc) — чекати наступні рядки
    const std::string text = pending.empty() ? line : pending + "\n" + line;
    if (needsMore(text)) {
        pending = text;
        return true;
    }
    pending.clear();
    Output* const out0 = out;
    Output* const err0 = errTo;
    const std::string* const in0 = in;
    const bool piped0 = piped;
    const int d0 = depth, fd0 = funcDepth, ld0 = loopDepth;
    if (!nilka::os::survive("sh", [&] { runProgram(text); })) { // забракло на сам розбір рядка
        out = out0;
        errTo = err0;
        in = in0;
        piped = piped0;
        depth = d0;
        funcDepth = fd0;
        loopDepth = ld0;
        status = 126;
        termOut->print("sh: out of memory\n");
    }
    if (quit && suStack.empty() && depth == 0)
        runTrap("EXIT"); // кінець сеансу
    if (quit && !suStack.empty()) { // exit із su — назад до попереднього користувача
        quit = false;
        uid = suStack.back().uid;
        nilka::os::setUid(uid);
        env = suStack.back().env;
        suStack.pop_back();
    }
    return !quit;
}

void Shell::cancelPending() {
    pending.clear();
}

int Shell::runChild(const std::string& cmd, Output& term, Output* out, const std::string* input,
                    const std::string& cwd, const std::map<std::string, std::string>& env,
                    std::function<bool()> interrupted, std::function<int(int)> tty) {
    Shell sh(term);
    sh.cwd = cwd.empty() ? "/" : cwd;
    if (!env.empty())
        sh.env = env;
    sh.interrupted = std::move(interrupted);
    if (out && out != &term) {
        sh.out = out;
        sh.piped = true;
    }
    sh.in = input;
    if (tty && !input) {
        // Байти від термінала батька: ^C батька (-2) — ^C дитини; перервали батька — розрив
        std::function<bool()> stop = sh.interrupted;
        sh.setInput([tty, stop](uint8_t* b, size_t n) -> int {
            if (stop && stop())
                return -1;
            int got = 0;
            while (size_t(got) < n) {
                const int c = tty(0);
                if (c == -2) {
                    b[got++] = 0x03;
                    break;
                }
                if (c < 0)
                    break;
                b[got++] = uint8_t(c);
            }
            return got;
        });
    }
    sh.runProgram(cmd);
    return sh.status;
}

void Shell::runLine(const std::string& line) {
    runProgram(line);
}

void Shell::runPipeline(const std::string& text) {
    const std::vector<std::string> stages = splitPipeline(text);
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

// alias: перше слово (поза лапками) — заміна; ланцюжок до 8, та сама назва вдруге не розгортається (alias ls='ls -F')
static std::string applyAliases(const Shell& sh, const std::string& text) {
    if (sh.aliases.empty())
        return text;
    std::string t = text;
    std::vector<std::string> used;
    for (int n = 0; n < 8; n++) {
        size_t b = t.find_first_not_of(" \t");
        if (b == std::string::npos)
            return t;
        if (t[b] == '\\') { // \ls — без alias
            t.erase(b, 1);
            return t;
        }
        size_t e = t.find_first_of(" \t;|&<>", b);
        if (e == std::string::npos)
            e = t.size();
        const std::string w = t.substr(b, e - b);
        const auto it = sh.aliases.find(w);
        if (it == sh.aliases.end() || std::find(used.begin(), used.end(), w) != used.end())
            return t;
        used.push_back(w);
        t = t.substr(0, b) + it->second + t.substr(e);
    }
    return t;
}

// Слово від i до пробілу поза лапками й підстановками -> де закінчилось
size_t wordEnd(const std::string& s, size_t i) {
    char quote = 0;
    for (; i < s.size(); i++) {
        const char c = s[i];
        if (quote == '\'') {
            if (c == quote)
                quote = 0;
            continue;
        }
        if (c == '\\') {
            i++;
            continue;
        }
        if (c == '`' || (c == '$' && i + 1 < s.size() && s[i + 1] == '(')) {
            const size_t e = skipSubst(s, i);
            if (e == std::string::npos)
                return s.size();
            i = e;
            continue;
        }
        if (c == '$' && i + 1 < s.size() && s[i + 1] == '{') {
            const size_t e = s.find('}', i);
            if (e == std::string::npos)
                return s.size();
            i = e;
            continue;
        }
        if (quote) {
            if (c == quote)
                quote = 0;
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (strchr(" \t\n<>", c)) {
            return i;
        }
    }
    return s.size();
}

// NAME=VALUE на початку команди: у name — ім'я, у end — кінець слова
static bool assignment(const std::string& s, size_t i, std::string& name, size_t& end) {
    size_t e = i;
    while (e < s.size() && nameChar(s[e], e == i))
        e++;
    if (e == i || e >= s.size() || s[e] != '=')
        return false;
    name = s.substr(i, e - i);
    end = wordEnd(s, e + 1);
    return true;
}

void Shell::runSub(const std::string& text) {
    if (funcDepth >= 64)
        return fail("sh: nesting too deep\n");
    const std::string savedCwd = cwd;
    const auto savedEnv = env;
    const Args savedParams = params;
    const auto savedTraps = traps;
    const auto savedLocals = locals;
    const auto savedFns = functions;
    const auto savedAliases = aliases;
    const bool savedE = errexit, savedX = xtrace, savedU = nounset, savedQuit = quit, savedRet = returning;
    const int savedBreak = breakN, savedCont = continueN, savedLoop = loopDepth;
    traps.clear();
    breakN = continueN = loopDepth = 0;
    depth++;
    funcDepth++;
    runProgram(text);
    runTrap("EXIT");
    funcDepth--;
    depth--;
    cwd = savedCwd;
    env = savedEnv;
    params = savedParams;
    traps = savedTraps;
    locals = savedLocals;
    functions = savedFns;
    aliases = savedAliases;
    errexit = savedE;
    xtrace = savedX;
    nounset = savedU;
    quit = savedQuit;
    returning = savedRet;
    breakN = savedBreak;
    continueN = savedCont;
    loopDepth = savedLoop;
}

void Shell::runSimple(const std::string& text0, const std::string* input, Output* target, bool last) {
    std::string text = applyAliases(*this, text0);
    badExpand = false;
    size_t at = text.find_first_not_of(" \t\n");
    if (at != std::string::npos && text[at] == '(') { // стадія конвеєра — підоболонка
        Output* savedOut = out;
        const std::string* savedIn = in;
        const bool savedPiped = piped;
        out = target;
        in = input;
        piped = target != termOut;
        runProgram(text);
        out = savedOut;
        in = savedIn;
        piped = savedPiped;
        return;
    }
    // NAME=VALUE ... — змінні оболонки (значення не ділиться на слова); далі команда — лише для неї
    std::vector<std::pair<std::string, std::string>> vars;
    bool subst = false;
    std::string name;
    size_t end = 0;
    while (at < text.size() && assignment(text, at, name, end)) {
        const std::string raw = text.substr(at + name.size() + 1, end - at - name.size() - 1);
        const Args v = split(expand(raw), nullptr, nullptr, true);
        if (badExpand) {
            status = 1;
            return;
        }
        for (size_t k = 0; k < raw.size(); k++)
            subst = subst || raw[k] == '`' || (raw[k] == '$' && raw[k + 1] == '(' && raw[k + 2] != '(');
        vars.emplace_back(name, v.empty() ? "" : v[0]);
        at = text.find_first_not_of(" \t\n", end);
        if (at == std::string::npos) {
            for (const auto& nv : vars)
                env[nv.first] = nv.second;
            if (!subst) // X=$(cmd) — код cmd
                status = 0;
            return;
        }
    }
    if (!vars.empty()) { // X=1 cmd
        std::vector<std::pair<bool, std::string>> old;
        for (const auto& nv : vars) {
            const auto it = env.find(nv.first);
            old.emplace_back(it != env.end(), it != env.end() ? it->second : "");
            env[nv.first] = nv.second;
        }
        runSimple(text.substr(at), input, target, last);
        for (size_t k = vars.size(); k-- > 0;) {
            if (old[k].first)
                env[vars[k].first] = old[k].second;
            else
                env.erase(vars[k].first);
        }
        return;
    }
    std::vector<bool> wild, quoted;
    Args args = split(expand(text), &wild, &quoted);
    if (badExpand) {
        status = 1;
        return;
    }
    if (args.empty())
        return;

    // Перенаправлення: > >> < 2> 2>> 2>&1 (і злитно: >file, 2>/dev/null)
    FILE* outFile = nullptr;
    FILE* errFile = nullptr;
    NullOutput nullOut;
    std::string inData;
    bool haveIn = false, errToOut = false, outNull = false, errNull = false;
    prevStatus = status;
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
        if (!op || quoted[i]) {
            i++;
            continue;
        }
        if (!strcmp(op, "2>&1")) {
            errToOut = true;
            args.erase(args.begin() + long(i));
            wild.erase(wild.begin() + long(i));
            quoted.erase(quoted.begin() + long(i));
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
        wild.erase(wild.begin() + long(i), wild.begin() + long(i + n));
        quoted.erase(quoted.begin() + long(i), quoted.begin() + long(i + n));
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

    args = globArgs(*this, args, wild); // маски * ? [...] (без збігу — як є)
    if (xtrace) { // set -x
        std::string l = "+";
        for (const std::string& w : args)
            l += " " + quoteArg(w);
        l += "\n";
        err().print(l.c_str());
    }
    const auto fn = functions.find(args[0]);
    const Command* cmd = fn == functions.end() ? findCommand(args[0]) : nullptr;
    // Не команда — файл: x.sh / ./x.sh — скрипт, x.lua — Lua; ім'я без '/' — пошук у PATH
    Args fileArgs;
    if (!cmd && fn == functions.end()) {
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
            if (lua) // команда: відносні шляхи — від папки оболонки, а не скрипта (/rom/bin)
                fileArgs.insert(fileArgs.begin() + 1, "--shell-cwd");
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
    const int d0 = depth, fd0 = funcDepth, ld0 = loopDepth;
    const bool enough = nilka::os::survive(run[0].c_str(), [&] {
        if (fn != functions.end()) {
            const auto f = fn->second; // копія: функція може перевизначити себе
            runFunction(*this, f, args);
        } else if (!cmd) {
            fail("sh: %s: not found\n", args[0].c_str());
            status = 127;
        } else if (fileArgs.empty() && args.size() == 2 && args[1] == "--help" && strcmp(cmd->name, "echo") && strcmp(cmd->name, "test") &&
                   strcmp(cmd->name, "[")) { // програми з PATH показують довідку самі
            this->out->printf("usage: %s\n", cmd->usage);
            status = 0;
        } else {
            cmd->fn(*this, run);
        }
    });
    if (!enough) { // команду обірвано, оболонка працює далі
        depth = d0;
        funcDepth = fd0;
        loopDepth = ld0;
        status = 126;
        termOut->print("sh: out of memory\n");
    }
    out = savedOut;
    errTo = savedErr;
    in = savedIn;
    piped = savedPiped;
    cmdName = savedName;
    (void)last;
    if (outFile && !nilka::fs::close(outFile)) { // віртуальний файл відхилив значення
        fail("sh: write error\n");
        status = 1;
    }
    if (errFile)
        nilka::fs::close(errFile);
}

bool Shell::runScript(const std::string& path, const Args& args, bool subshell) {
    FILE* f = nilka::fs::open(path, "rb");
    if (!f)
        return false;
    std::string text;
    char b[512];
    size_t k;
    while ((k = fread(b, 1, sizeof b, f)) > 0)
        text.append(b, k);
    fclose(f);
    runText(text, args, subshell);
    return true;
}

void Shell::runText(const std::string& text, const Args& args, bool subshell) {
    if (depth >= 8)
        return fail("sh: scripts nested too deep\n");
    depth++;
    const std::string savedCwd = cwd;
    const auto savedEnv = env;
    const Args savedParams = params;
    const auto savedTraps = traps;
    const auto savedAliases = aliases;
    const bool savedE = errexit, savedX = xtrace, savedU = nounset;
    if (subshell) // новий скрипт — без trap батька
        traps.clear();
    params = args; // $0 — ім'я скрипта
    runProgram(text);
    if (interrupted && interrupted() && traps.count("INT")) { // ^C: обробник, потім EXIT
        sig->fetch_and(~SIG_INT);
        inIntr = false;
        runTrap("INT");
        status = 130;
    }
    if (subshell)
        runTrap("EXIT");
    params = savedParams;
    depth--;
    if (subshell) {
        cwd = savedCwd;
        env = savedEnv; // sh — змінні не виходять назовні (як підоболонка)
        traps = savedTraps;
        aliases = savedAliases;
        errexit = savedE;
        xtrace = savedX;
        nounset = savedU;
    }
    quit = false; // exit у скрипті (і в source) завершує скрипт, не сесію
    returning = false;
    breakN = continueN = 0;
}

} // namespace shell
