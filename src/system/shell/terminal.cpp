#include "terminal.h"

#include "system/procs.h"

#include <string.h>

#include <ctype.h>
#include <nilka.h>

#include <algorithm>
#include <vector>

#include "commands.h"

namespace shell {

namespace {
constexpr size_t MAX_LINE = 256;
constexpr size_t HISTORY = 64; // у пам'яті (↑↓)
constexpr size_t HISTFILE_KEEP = 300; // у файлі після обрізання
constexpr size_t HISTFILE_MAX = 600; // довший — обрізати при вході
constexpr int MAX_LOGIN_TRIES = 3;
} // namespace

Terminal::Terminal(Output& out, std::function<std::string()> password, std::string name)
    : out(out), sh(out), password(std::move(password)), name(std::move(name)) {
}

Terminal::~Terminal() {
    if (pid)
        procs::remove(pid);
}

void Terminal::start() {
    // Сеанс — процес "sh" (ps, kill PID — закрити); команди — його дочірні процеси
    pid = procs::add("sh", "-sh (" + name + ")", [s = sh.sig] { s->fetch_or(2); });
    sh.banner();
    login = password && !password().empty();
    if (!login) {
        sh.profile();
        loadHistory();
    }
    promptNow();
}

void Terminal::promptNow() {
    out.print(login ? "Password: " : sh.prompt().c_str());
}

void Terminal::key(uint8_t c) {
    if (!alive_)
        return;
    // ESC-послідовності: ESC [ (CSI, з числовим параметром для "~") і ESC O (SS3 — режим «application cursor»)
    if (esc == Esc::Esc) {
        esc = c == '[' ? Esc::Csi : c == 'O' ? Esc::Ss3 : Esc::None;
        escParam = 0;
        return;
    }
    if (esc == Esc::Csi || esc == Esc::Ss3) {
        if (c >= '0' && c <= '9') {
            escParam = escParam * 10 + (c - '0');
            return;
        }
        if (c >= 0x40 && c <= 0x7e) {
            esc = Esc::None;
            if (!login)
                escape(char(c), escParam);
        }
        return; // ';' та інше всередині — ковтаємо
    }
    if (c == 0x1b) {
        esc = Esc::Esc;
        return;
    }
    // Продовження символу UTF-8
    if (utf8Need) {
        if ((c & 0xC0) == 0x80) {
            utf8 += char(c);
            if (--utf8Need == 0) {
                insert(utf8);
                utf8.clear();
            }
            return;
        }
        utf8.clear(); // битий — відкинути
        utf8Need = 0;
    }

    const bool afterCr = lastCr;
    lastCr = c == '\r';
    if (c == '\r' || (c == '\n' && !afterCr)) {
        submit();
        return;
    }
    if (c == '\n' || c == 0)
        return; // \r\n або \r\0
    if (login) { // пароль: без ехо і редагування
        if (c == 0x7f || c == 0x08) {
            if (!line.empty())
                line.pop_back();
        } else if (c == 0x03) {
            line.clear();
            out.print("^C\n");
            promptNow();
        } else if (c == 0x04 && line.empty()) {
            out.print("\n");
            alive_ = false;
        } else if (c >= 0x20 && line.size() < MAX_LINE) {
            line += char(c);
        }
        return;
    }
    switch (c) {
        case 0x7f:
        case 0x08: // Backspace
            if (cur > 0)
                eraseRange(prevChar(cur), cur);
            return;
        case 0x01: // ^A
            moveTo(0);
            return;
        case 0x05: // ^E
            moveTo(line.size());
            return;
        case 0x02: // ^B
            moveTo(prevChar(cur));
            return;
        case 0x06: // ^F
            moveTo(nextChar(cur));
            return;
        case 0x15: // ^U
            eraseRange(0, cur);
            return;
        case 0x0b: // ^K
            eraseRange(cur, line.size());
            return;
        case 0x17: { // ^W — слово ліворуч (з пробілами перед ним)
            size_t p = cur;
            while (p > 0 && line[p - 1] == ' ')
                p--;
            while (p > 0 && line[p - 1] != ' ')
                p--;
            eraseRange(p, cur);
            return;
        }
        case 0x0c: // ^L
            out.print("\x1b[2J\x1b[H");
            redraw();
            return;
        case 0x09: // Tab
            complete();
            return;
        case 0x03: // ^C
            sh.cancelPending();
            line.clear();
            cur = 0;
            histPos = -1;
            out.print("^C\n");
            promptNow();
            return;
        case 0x04:
            if (!line.empty()) { // як Del
                if (cur < line.size())
                    eraseRange(cur, nextChar(cur));
                return;
            }
            out.print("\n");
            if (sh.mode) { // ^D у REPL — вийти з нього
                sh.mode = nullptr;
                promptNow();
            } else {
                alive_ = false;
            }
            return;
        default:
            break;
    }
    if (c < 0x20)
        return;
    if (c >= 0x80) { // початок UTF-8
        utf8Need = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 0;
        if (utf8Need)
            utf8 = char(c);
        return;
    }
    insert(std::string(1, char(c)));
}

void Terminal::escape(char final, int param) {
    switch (final) {
        case 'A':
            historyStep(-1);
            break;
        case 'B':
            historyStep(1);
            break;
        case 'C':
            moveTo(nextChar(cur));
            break;
        case 'D':
            moveTo(prevChar(cur));
            break;
        case 'H':
            moveTo(0);
            break;
        case 'F':
            moveTo(line.size());
            break;
        case '~':
            if (param == 1 || param == 7)
                moveTo(0);
            else if (param == 4 || param == 8)
                moveTo(line.size());
            else if (param == 3 && cur < line.size())
                eraseRange(cur, nextChar(cur));
            break;
        default:
            break;
    }
}

size_t Terminal::prevChar(size_t pos) const {
    if (pos == 0)
        return 0;
    pos--;
    while (pos > 0 && (uint8_t(line[pos]) & 0xC0) == 0x80)
        pos--;
    return pos;
}

size_t Terminal::nextChar(size_t pos) const {
    if (pos >= line.size())
        return line.size();
    pos++;
    while (pos < line.size() && (uint8_t(line[pos]) & 0xC0) == 0x80)
        pos++;
    return pos;
}

// Символів (колонок) у шматку UTF-8
static size_t columns(const std::string& s, size_t from = 0, size_t to = std::string::npos) {
    size_t n = 0;
    to = std::min(to, s.size());
    for (size_t i = from; i < to; i++)
        if ((uint8_t(s[i]) & 0xC0) != 0x80)
            n++;
    return n;
}

static void back(Output& out, size_t n) {
    static const char bs[] = "\b\b\b\b\b\b\b\b\b\b\b\b\b\b\b\b";
    while (n) {
        const size_t k = std::min(n, sizeof(bs) - 1);
        out.write(bs, k);
        n -= k;
    }
}

void Terminal::insert(const std::string& s) {
    if (line.size() + s.size() > MAX_LINE)
        return;
    line.insert(cur, s);
    out.write(line.data() + cur, line.size() - cur); // вставлене і хвіст
    cur += s.size();
    back(out, columns(line, cur));
}

void Terminal::eraseRange(size_t from, size_t to) {
    if (from >= to)
        return;
    moveTo(from);
    const size_t gone = columns(line, from, to);
    line.erase(from, to - from);
    out.write(line.data() + cur, line.size() - cur);
    out.print(std::string(gone, ' '));
    back(out, columns(line, cur) + gone);
}

void Terminal::moveTo(size_t pos) {
    if (pos < cur)
        back(out, columns(line, pos, cur));
    else if (pos > cur)
        out.write(line.data() + cur, pos - cur);
    cur = pos;
}

void Terminal::replaceLine(const std::string& s) {
    moveTo(0);
    const size_t old = columns(line);
    line = s;
    out.print(line);
    const size_t now = columns(line);
    if (old > now) {
        out.print(std::string(old - now, ' '));
        back(out, old - now);
    }
    cur = line.size();
}

void Terminal::redraw() {
    promptNow();
    out.print(line);
    back(out, columns(line, cur));
}

namespace {

bool startsNoCase(const std::string& s, const std::string& prefix) {
    if (s.size() < prefix.size())
        return false;
    for (size_t i = 0; i < prefix.size(); i++)
        if (tolower(uint8_t(s[i])) != tolower(uint8_t(prefix[i])))
            return false;
    return true;
}

std::string escapeSpaces(const std::string& s) {
    std::string r;
    for (char ch : s) {
        if (ch == ' ' || ch == '"' || ch == '\'' || ch == '\\')
            r += '\\';
        r += ch;
    }
    return r;
}

} // namespace

void Terminal::complete() {
    if (sh.mode)
        return; // REPL Lua — без доповнення
    // Слово під курсором: від пробілу (не екранованого) до курсора
    size_t ws = cur;
    while (ws > 0 && !(line[ws - 1] == ' ' && (ws < 2 || line[ws - 2] != '\\')))
        ws--;
    std::string word;
    for (size_t i = ws; i < cur; i++) {
        if (line[i] == '\\' && i + 1 < cur)
            i++;
        word += line[i];
    }
    bool first = true;
    for (size_t i = 0; i < ws; i++)
        first = first && line[i] == ' ';

    struct Cand {
        std::string name;
        bool dir;
    };
    std::vector<Cand> cands;
    std::string prefix = word; // що замінюється (частина після останнього /)
    if (first && word.find('/') == std::string::npos) {
        size_t n = 0;
        const Command* cmds = commands(n);
        for (size_t i = 0; i < n; i++)
            if (startsNoCase(cmds[i].name, word))
                cands.push_back({cmds[i].name, false});
        // Команди-файли з PATH (без .sh / .lua)
        const std::string path = sh.getenv("PATH");
        size_t from = 0;
        while (from <= path.size()) {
            size_t c = path.find(':', from);
            if (c == std::string::npos)
                c = path.size();
            const std::string dir = path.substr(from, c - from);
            from = c + 1;
            std::vector<nilka::fs::Entry> es;
            if (dir.empty() || !nilka::fs::list(sh.resolve(dir), es))
                continue;
            for (const auto& e : es) {
                if (e.dir)
                    continue;
                std::string nm = e.name;
                for (const char* ext : {".sh", ".lua"}) {
                    const size_t k = strlen(ext);
                    if (nm.size() > k && nm.compare(nm.size() - k, k, ext) == 0)
                        nm.resize(nm.size() - k);
                }
                bool dup = false;
                for (const Cand& x : cands)
                    dup = dup || x.name == nm;
                if (!dup && startsNoCase(nm, word))
                    cands.push_back({nm, false});
            }
        }
    } else {
        const size_t slash = word.rfind('/');
        const std::string dirPart = slash == std::string::npos ? std::string() : word.substr(0, slash + 1);
        prefix = slash == std::string::npos ? word : word.substr(slash + 1);
        const std::string dir = dirPart.empty() ? sh.cwd : sh.resolve(dirPart);
        std::vector<nilka::fs::Entry> entries;
        if (dir == "/") {
            for (const std::string& r : nilka::fs::roots()) {
                nilka::fs::Entry e;
                if (nilka::fs::mounted(r.c_str()) && nilka::fs::stat(r, e))
                    entries.push_back({r.substr(1), e.dir, e.size});
            }
        } else {
            nilka::fs::list(dir, entries);
        }
        for (const auto& e : entries)
            if (startsNoCase(e.name, prefix) && (e.name[0] != '.' || (!prefix.empty() && prefix[0] == '.')))
                cands.push_back({e.name, e.dir});
    }
    if (cands.empty())
        return;
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
        return a.name < b.name;
    });
    // Байти в рядку, що займає prefix (з екрануванням)
    size_t ps = cur;
    for (size_t left = prefix.size(); left > 0 && ps > ws; left--) {
        ps--;
        if (ps > ws && line[ps - 1] == '\\')
            ps--;
    }
    if (cands.size() == 1) {
        const Cand& c = cands[0];
        eraseRange(ps, cur);
        insert(escapeSpaces(c.name) + (c.dir ? "/" : " "));
        return;
    }
    // Спільна частина (без регістру; написання — з першого)
    size_t common = cands[0].name.size();
    for (const Cand& c : cands) {
        size_t k = 0;
        while (k < common && k < c.name.size() && tolower(uint8_t(c.name[k])) == tolower(uint8_t(cands[0].name[k])))
            k++;
        common = k;
    }
    if (common > prefix.size()) {
        eraseRange(ps, cur);
        insert(escapeSpaces(cands[0].name.substr(0, common)));
        return;
    }
    // Нема що додати — показати варіанти
    out.print("\n");
    size_t width = 0;
    for (const Cand& c : cands)
        width = std::max(width, columns(c.name) + (c.dir ? 1 : 0));
    const size_t perLine = std::max<size_t>(1, 78 / (width + 2));
    for (size_t i = 0; i < cands.size(); i++) {
        const std::string t = cands[i].name + (cands[i].dir ? "/" : "");
        out.print(t);
        const bool eol = (i + 1) % perLine == 0 || i + 1 == cands.size();
        out.print(eol ? std::string("\n") : std::string(width + 2 - columns(t), ' '));
    }
    redraw();
}

void Terminal::submit() {
    out.print("\n");
    const std::string l = line;
    line.clear();
    cur = 0;
    histPos = -1;
    if (login) {
        if (l == password()) {
            login = false;
            nilka::os::log("[%s] logged in\n", name.c_str());
            sh.profile();
            loadHistory();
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
        appendHistory(l);
    }
    sh.resetInput();
    const int cmdPid = procs::add("cmd", l.size() > 60 ? l.substr(0, 57) + "..." : l, [s = sh.sig] { s->fetch_or(1); }, pid);
    const bool ok = sh.exec(l);
    procs::remove(cmdPid);
    sh.resetInput(); // набране під час команди (і не прочитане нею) — не в наступний рядок
    if (!ok) {
        alive_ = false;
        return;
    }
    promptNow();
}

void Terminal::loadHistory() {
    const std::string f = sh.historyFile();
    if (f.empty())
        return;
    FILE* fp = nilka::fs::open(f, "r");
    if (!fp)
        return;
    std::deque<std::string> last;
    size_t total = 0;
    char buf[MAX_LINE + 4];
    while (fgets(buf, sizeof(buf), fp)) {
        size_t n = strlen(buf);
        while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
            buf[--n] = 0;
        if (!n)
            continue;
        total++;
        if (last.empty() || last.back() != buf) {
            last.emplace_back(buf);
            if (last.size() > HISTORY)
                last.pop_front();
        }
    }
    fclose(fp);
    history = std::move(last);
    if (total <= HISTFILE_MAX)
        return;
    // Обрізати: лишити останні HISTFILE_KEEP рядків (потоково, без копії файлу в пам'яті)
    FILE* in = nilka::fs::open(f, "r");
    const std::string tmp = f + ".tmp";
    FILE* out = in ? nilka::fs::open(tmp, "w") : nullptr;
    if (out) {
        size_t i = 0;
        while (fgets(buf, sizeof(buf), in)) {
            const size_t n = strlen(buf);
            if (n == 0 || buf[0] == '\n' || buf[0] == '\r')
                continue;
            if (i++ >= total - HISTFILE_KEEP)
                fputs(buf, out);
        }
        fclose(out);
    }
    if (in)
        fclose(in);
    if (out && nilka::fs::remove(f))
        nilka::fs::rename(tmp, f);
}

void Terminal::appendHistory(const std::string& l) {
    // REPL Lua — не команди оболонки; рядок із пробілу на початку — не зберігати (як HISTCONTROL=ignorespace)
    if (sh.mode || l[0] == ' ')
        return;
    const std::string f = sh.historyFile();
    if (f.empty())
        return;
    if (FILE* fp = nilka::fs::open(f, "a")) {
        fputs(l.c_str(), fp);
        fputc('\n', fp);
        fclose(fp);
    }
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
    replaceLine(next);
}

} // namespace shell
