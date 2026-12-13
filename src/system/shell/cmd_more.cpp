// Ще утиліти: sed awk less/more diff md5sum sha256sum base64 du stat ln watch time yes rev edit/nano.
// Регулярні вирази — міні-regex з cmd_text.cpp (. * + ? [] ^ $ | \d \w \s; без груп).
#include <ctype.h>
#include <math.h>
#include <stdarg.h>

#include <algorithm>
#include <map>
#include <memory>

#include "cmdutil.h"

namespace shell {

bool reFind(const std::string& re, const std::string& text, size_t from, bool ic, size_t& s, size_t& e);
bool reMatch(const std::string& re, const std::string& text, bool ic);

namespace fs = nilka::fs;

namespace {

std::string joinArgs(const Args& a, size_t from) {
    std::string r;
    for (size_t i = from; i < a.size(); i++) {
        if (i > from)
            r += ' ';
        if (a[i].empty() || a[i].find_first_of(" \t'\"\\$|;&<>") != std::string::npos) {
            r += '\'';
            for (char c : a[i])
                r += c == '\'' ? std::string("'\\''") : std::string(1, c);
            r += '\'';
        } else {
            r += a[i];
        }
    }
    return r;
}

bool readAll(Shell& sh, const std::string& name, std::string& data) {
    Input in;
    if (!in.open(sh, name))
        return false;
    char b[1024];
    size_t n;
    while ((n = in.read(b, sizeof b)) > 0)
        data.append(b, n);
    return true;
}

std::vector<std::string> toLines(const std::string& s) {
    std::vector<std::string> v;
    size_t p = 0;
    while (p < s.size()) {
        size_t e = s.find('\n', p);
        if (e == std::string::npos)
            e = s.size();
        std::string l = s.substr(p, e - p);
        if (!l.empty() && l.back() == '\r')
            l.pop_back();
        v.push_back(l);
        p = e + 1;
    }
    return v;
}

bool stopped(Shell& sh) {
    return sh.interrupted && sh.interrupted();
}

// ---------------------------------------------------------------- термінал: клавіші й розмір

enum Key {
    K_NONE = -1, K_GONE = -2, K_UP = 0x100, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_PGUP, K_PGDN, K_DEL
};

int getKey(Shell& sh) {
    const int c = sh.readByte(-1);
    if (c < 0)
        return K_GONE;
    if (c != 0x1b)
        return c;
    int d = sh.readByte(60);
    if (d < 0)
        return 0x1b;
    if (d != '[' && d != 'O')
        return 0x1b;
    int n = 0, f;
    while ((f = sh.readByte(60)) >= '0' && f <= '9')
        n = n * 10 + (f - '0');
    while (f == ';') { // модифікатори — ковтаємо
        while ((f = sh.readByte(60)) >= '0' && f <= '9') {
        }
    }
    switch (f) {
        case 'A': return K_UP;
        case 'B': return K_DOWN;
        case 'C': return K_RIGHT;
        case 'D': return K_LEFT;
        case 'H': return K_HOME;
        case 'F': return K_END;
        case '~':
            switch (n) {
                case 1: case 7: return K_HOME;
                case 4: case 8: return K_END;
                case 3: return K_DEL;
                case 5: return K_PGUP;
                case 6: return K_PGDN;
            }
    }
    return K_NONE;
}

void termSize(Shell& sh, int& rows, int& cols) {
    rows = 24;
    cols = 80;
    sh.term().print("\x1b" "7\x1b[999;999H\x1b[6n\x1b" "8");
    std::string r;
    const uint32_t t0 = nilka::os::millis();
    while (nilka::os::millis() - t0 < 400) {
        const int c = sh.readByte(100);
        if (c < 0)
            continue;
        if (c == 0x1b)
            r.clear();
        r += char(c);
        if (c == 'R')
            break;
    }
    int a, b;
    if (sscanf(r.c_str(), "\x1b[%d;%dR", &a, &b) == 2 && a > 4 && b > 10) {
        rows = a;
        cols = b;
    }
}

size_t nextChar(const std::string& s, size_t i) {
    if (i >= s.size())
        return s.size();
    i++;
    while (i < s.size() && (uint8_t(s[i]) & 0xC0) == 0x80)
        i++;
    return i;
}

size_t prevChar(const std::string& s, size_t i) {
    if (!i)
        return 0;
    i--;
    while (i > 0 && (uint8_t(s[i]) & 0xC0) == 0x80)
        i--;
    return i;
}

// Видима ширина (табуляція — до кратного 4)
int dispCol(const std::string& s, size_t upto) {
    int c = 0;
    for (size_t i = 0; i < upto && i < s.size(); i = nextChar(s, i))
        c = s[i] == '\t' ? (c / 4 + 1) * 4 : c + 1;
    return c;
}

// Частина рядка для екрана: від стовпця off, не ширше w
std::string clip(const std::string& s, int off, int w) {
    std::string r;
    int c = 0;
    for (size_t i = 0; i < s.size(); i = nextChar(s, i)) {
        const size_t j = nextChar(s, i);
        if (s[i] == '\t') {
            const int n = (c / 4 + 1) * 4;
            for (; c < n; c++)
                if (c >= off && c < off + w)
                    r += ' ';
            continue;
        }
        if (c >= off && c < off + w)
            r.append(s, i, j - i);
        c++;
        if (c >= off + w)
            break;
    }
    return r;
}

// Рядок унизу екрана (запит): Enter — true, Esc/^C — false
bool prompt(Shell& sh, int row, const std::string& q, std::string& ans) {
    ans.clear();
    for (;;) {
        sh.term().printf("\x1b[%d;1H\x1b[7m%s\x1b[0m %s\x1b[K", row, q.c_str(), ans.c_str());
        const int k = getKey(sh);
        if (k == '\r')
            return true;
        if (k == K_GONE || k == 0x1b || k == 3)
            return false;
        if (k == 0x7f || k == 8) {
            if (!ans.empty())
                ans.erase(prevChar(ans, ans.size()));
        } else if (k >= 0x20 && k < 0x100) {
            ans += char(k);
        }
    }
}

// ---------------------------------------------------------------- less / more

void cmdLess(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    std::string data;
    for (const std::string& f : inputs(o))
        if (!readAll(sh, f, data))
            return;
    if (!sh.interactive() || sh.piped) {
        sh.o().print(data);
        return;
    }
    const std::vector<std::string> lines = toLines(data);
    const std::string name = o.rest.empty() ? "(stdin)" : o.rest[0];
    int rows, cols;
    termSize(sh, rows, cols);
    const int page = rows - 1;
    sh.term().print("\x1b[?1049h\x1b[?25l");
    long top = 0;
    const long maxTop = std::max(0L, long(lines.size()) - page);
    std::string search;
    for (;;) {
        std::string scr = "\x1b[H";
        for (int r = 0; r < page; r++) {
            const long i = top + r;
            if (i < long(lines.size()))
                scr += clip(lines[size_t(i)], 0, cols);
            else
                scr += "~";
            scr += "\x1b[K\r\n";
        }
        const long last = std::min(long(lines.size()), top + page);
        char st[160];
        snprintf(st, sizeof st, "%s  %ld-%ld/%u (%d%%)  q quit, space/b page, / search", name.c_str(),
                 lines.empty() ? 0 : top + 1, last, unsigned(lines.size()),
                 lines.empty() ? 100 : int(last * 100 / long(lines.size())));
        scr += "\x1b[7m" + clip(st, 0, cols - 1) + "\x1b[0m\x1b[K";
        sh.term().print(scr);
        const int k = getKey(sh);
        if (k == K_GONE || k == 'q' || k == 'Q' || k == 3)
            break;
        if (k == ' ' || k == 'f' || k == K_PGDN)
            top += page;
        else if (k == 'b' || k == K_PGUP)
            top -= page;
        else if (k == 'j' || k == '\r' || k == K_DOWN)
            top++;
        else if (k == 'k' || k == K_UP)
            top--;
        else if (k == 'g' || k == K_HOME || k == '<')
            top = 0;
        else if (k == 'G' || k == K_END || k == '>')
            top = maxTop;
        else if (k == '/' || k == 'n') {
            if (k == '/' && !prompt(sh, rows, "/", search))
                continue;
            if (search.empty())
                continue;
            for (long i = top + 1; i < long(lines.size()); i++)
                if (reMatch(search, lines[size_t(i)], false)) {
                    top = i;
                    break;
                }
        }
        top = std::max(0L, std::min(top, maxTop));
    }
    sh.term().print("\x1b[?25h\x1b[?1049l");
}

// ---------------------------------------------------------------- редактор (nano-подібний)

struct Editor {
    Shell& sh;
    std::string path, name;
    std::vector<std::string> lines{""};
    size_t row = 0, col = 0; // col — байт у рядку
    long top = 0;
    int off = 0, rows = 24, cols = 80;
    bool modified = false, trailingNl = true;
    std::string msg, cut, search;
    bool lastCut = false;

    explicit Editor(Shell& sh) : sh(sh) {
    }

    bool load() {
        fs::Entry e;
        if (!fs::stat(path, e))
            return true; // новий файл
        if (e.dir) {
            sh.fail("edit: %s: is a directory\n", name.c_str());
            return false;
        }
        if (e.size > 512 * 1024) {
            sh.fail("edit: %s: too big\n", name.c_str());
            return false;
        }
        FILE* f = fs::open(path, "rb");
        if (!f) {
            sh.fail("edit: %s: can't open\n", name.c_str());
            return false;
        }
        std::string d;
        char b[1024];
        size_t n;
        while ((n = fread(b, 1, sizeof b, f)) > 0)
            d.append(b, n);
        fclose(f);
        lines = toLines(d);
        trailingNl = d.empty() || d.back() == '\n';
        if (lines.empty())
            lines.push_back("");
        return true;
    }

    bool save() {
        FILE* f = fs::open(path, "wb");
        if (!f) {
            msg = "Can't write " + name;
            return false;
        }
        for (size_t i = 0; i < lines.size(); i++) {
            fwrite(lines[i].data(), 1, lines[i].size(), f);
            if (i + 1 < lines.size() || trailingNl)
                fputc('\n', f);
        }
        fclose(f);
        modified = false;
        msg = "Saved " + std::to_string(lines.size()) + " lines";
        return true;
    }

    void draw() {
        const int text = rows - 2;
        if (long(row) < top)
            top = long(row);
        if (long(row) >= top + text)
            top = long(row) - text + 1;
        const int dc = dispCol(lines[row], col);
        if (dc < off)
            off = dc;
        if (dc >= off + cols - 1)
            off = dc - cols + 2;
        std::string s = "\x1b[?25l\x1b[H\x1b[7m";
        std::string title = " edit: " + name + (modified ? "  [modified]" : "");
        char pos[32];
        snprintf(pos, sizeof pos, "%u:%d ", unsigned(row + 1), dc + 1);
        title = clip(title, 0, cols - int(strlen(pos)) - 1);
        s += title + std::string(size_t(std::max(1, cols - dispCol(title, title.size()) - int(strlen(pos)))), ' ') +
             pos + "\x1b[0m\r\n";
        for (int r = 0; r < text; r++) {
            const long i = top + r;
            if (i < long(lines.size()))
                s += clip(lines[size_t(i)], off, cols);
            s += "\x1b[K\r\n";
        }
        if (!msg.empty())
            s += "\x1b[7m" + clip(msg, 0, cols - 1) + "\x1b[0m\x1b[K";
        else
            s += clip("^S save  ^X exit  ^K cut  ^U paste  ^F find  ^G go to line", 0, cols - 1) + "\x1b[K";
        char cur[32];
        snprintf(cur, sizeof cur, "\x1b[%ld;%dH\x1b[?25h", long(row) - top + 2, dc - off + 1);
        s += cur;
        sh.term().print(s);
        msg.clear();
    }

    void fixCol() {
        if (col > lines[row].size())
            col = lines[row].size();
        while (col > 0 && (uint8_t(lines[row][col]) & 0xC0) == 0x80)
            col--;
    }

    void vertical(long d) {
        const int want = dispCol(lines[row], col);
        row = size_t(std::max(0L, std::min(long(lines.size()) - 1, long(row) + d)));
        col = 0;
        while (col < lines[row].size() && dispCol(lines[row], nextChar(lines[row], col)) <= want)
            col = nextChar(lines[row], col);
    }

    void run() {
        termSize(sh, rows, cols);
        sh.term().print("\x1b[?1049h");
        for (;;) {
            draw();
            const int k = getKey(sh);
            const bool wasCut = lastCut;
            lastCut = false;
            if (k == 0x18 || k == K_GONE || k == 3) { // ^X
                if (modified && k != K_GONE) {
                    std::string ans;
                    if (!prompt(sh, rows, "Save changes? (y/n)", ans))
                        continue;
                    if (ans == "y" || ans == "Y") {
                        if (!save())
                            continue;
                    } else if (ans != "n" && ans != "N") {
                        continue;
                    }
                }
                break;
            }
            std::string& l = lines[row];
            switch (k) {
                case 0x13: // ^S
                    save();
                    break;
                case K_UP: vertical(-1); break;
                case K_DOWN: vertical(1); break;
                case K_PGUP: vertical(-(rows - 3)); break;
                case K_PGDN: vertical(rows - 3); break;
                case K_LEFT:
                    if (col)
                        col = prevChar(l, col);
                    else if (row) {
                        row--;
                        col = lines[row].size();
                    }
                    break;
                case K_RIGHT:
                    if (col < l.size())
                        col = nextChar(l, col);
                    else if (row + 1 < lines.size()) {
                        row++;
                        col = 0;
                    }
                    break;
                case K_HOME:
                case 0x01:
                    col = 0;
                    break;
                case K_END:
                case 0x05:
                    col = l.size();
                    break;
                case '\r':
                    lines.insert(lines.begin() + long(row) + 1, l.substr(col));
                    lines[row].erase(col);
                    row++;
                    col = 0;
                    modified = true;
                    break;
                case 0x7f:
                case 0x08:
                    if (col) {
                        const size_t p = prevChar(l, col);
                        l.erase(p, col - p);
                        col = p;
                    } else if (row) {
                        col = lines[row - 1].size();
                        lines[row - 1] += l;
                        lines.erase(lines.begin() + long(row));
                        row--;
                    }
                    modified = true;
                    break;
                case K_DEL:
                case 0x04:
                    if (col < l.size())
                        l.erase(col, nextChar(l, col) - col);
                    else if (row + 1 < lines.size()) {
                        l += lines[row + 1];
                        lines.erase(lines.begin() + long(row) + 1);
                    }
                    modified = true;
                    break;
                case 0x0b: // ^K
                    if (!wasCut)
                        cut.clear();
                    cut += l + "\n";
                    if (lines.size() > 1)
                        lines.erase(lines.begin() + long(row));
                    else
                        lines[0].clear();
                    if (row >= lines.size())
                        row = lines.size() - 1;
                    col = 0;
                    lastCut = true;
                    modified = true;
                    break;
                case 0x15: { // ^U
                    const std::vector<std::string> ins = toLines(cut);
                    lines.insert(lines.begin() + long(row), ins.begin(), ins.end());
                    row += ins.size();
                    if (row >= lines.size())
                        row = lines.size() - 1;
                    col = 0;
                    modified = modified || !ins.empty();
                    break;
                }
                case 0x06: // ^F
                case 0x17: { // ^W
                    std::string q;
                    if (!prompt(sh, rows, "Search:", q))
                        break;
                    if (!q.empty())
                        search = q;
                    if (search.empty())
                        break;
                    bool found = false;
                    for (size_t n = 0; n <= lines.size() && !found; n++) {
                        const size_t r = (row + n) % lines.size();
                        const size_t from = n == 0 ? col + 1 : 0;
                        const size_t p = from <= lines[r].size() ? lines[r].find(search, from) : std::string::npos;
                        if (p != std::string::npos) {
                            row = r;
                            col = p;
                            found = true;
                        }
                    }
                    if (!found)
                        msg = "Not found: " + search;
                    break;
                }
                case 0x07: { // ^G
                    std::string q;
                    if (prompt(sh, rows, "Line:", q) && atoi(q.c_str()) > 0) {
                        row = std::min(lines.size(), size_t(atoi(q.c_str()))) - 1;
                        col = 0;
                    }
                    break;
                }
                case '\t':
                default:
                    if (k == '\t' || (k >= 0x20 && k < 0x100 && k != 0x7f)) {
                        l.insert(col, 1, char(k));
                        col++;
                        modified = true;
                    }
                    break;
            }
            fixCol();
        }
        sh.term().print("\x1b[?1049l");
    }
};

void cmdEdit(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    if (!sh.interactive()) {
        sh.fail("%s: needs a terminal\n", a[0].c_str());
        return;
    }
    Editor ed(sh);
    ed.name = a[1];
    ed.path = sh.resolve(a[1]);
    if (!ed.load())
        return;
    ed.run();
}

// ---------------------------------------------------------------- sed

std::string breToEre(const std::string& re) {
    std::string r;
    for (size_t i = 0; i < re.size(); i++) {
        const char c = re[i];
        if (c == '\\' && i + 1 < re.size()) {
            const char n = re[i + 1];
            if (n == '+' || n == '?' || n == '|') {
                r += n;
                i++;
                continue;
            }
            r += c;
            r += n;
            i++;
            continue;
        }
        if (c == '+' || c == '?' || c == '|') {
            r += '\\';
            r += c;
            continue;
        }
        if (c == '[') { // клас — як є
            const size_t e = re.find(']', i + 2);
            if (e != std::string::npos) {
                r.append(re, i, e - i + 1);
                i = e;
                continue;
            }
        }
        r += c;
    }
    return r;
}

struct SedAddr {
    char kind = 0; // 0 — немає, 'n' — номер, '$', '/' — regex
    long n = 0;
    std::string re;
};

struct SedCmd {
    SedAddr a1, a2;
    bool neg = false, inRange = false;
    char cmd = 0;
    std::string re, rep, text;
    bool g = false, ic = false, print = false;
    int nth = 1;
};

// Частина до неекранованого delim; \delim -> delim, \n -> перенос (у rep)
bool sedPart(const std::string& s, size_t& i, char delim, std::string& out, bool rep) {
    out.clear();
    for (; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char n = s[++i];
            if (n == delim)
                out += n;
            else if (n == 'n' && rep)
                out += '\n';
            else {
                out += '\\';
                out += n;
            }
            continue;
        }
        if (s[i] == delim) {
            i++;
            return true;
        }
        out += s[i];
    }
    return false;
}

bool sedAddr(const std::string& s, size_t& i, SedAddr& a, bool ere) {
    if (i < s.size() && isdigit(uint8_t(s[i]))) {
        a.kind = 'n';
        a.n = strtol(s.c_str() + i, nullptr, 10);
        while (i < s.size() && isdigit(uint8_t(s[i])))
            i++;
    } else if (i < s.size() && s[i] == '$') {
        a.kind = '$';
        i++;
    } else if (i < s.size() && (s[i] == '/' || s[i] == '\\')) {
        char d = '/';
        if (s[i] == '\\') {
            d = s[++i];
        }
        i++;
        if (!sedPart(s, i, d, a.re, false))
            return false;
        if (!ere)
            a.re = breToEre(a.re);
        a.kind = '/';
    }
    return true;
}

bool sedParse(const std::string& s, std::vector<SedCmd>& cmds, bool ere, std::string& err) {
    size_t i = 0;
    for (;;) {
        while (i < s.size() && (isspace(uint8_t(s[i])) || s[i] == ';'))
            i++;
        if (i >= s.size())
            return true;
        SedCmd c;
        if (!sedAddr(s, i, c.a1, ere)) {
            err = "unterminated address regex";
            return false;
        }
        if (c.a1.kind && i < s.size() && s[i] == ',') {
            i++;
            if (!sedAddr(s, i, c.a2, ere) || !c.a2.kind) {
                err = "bad second address";
                return false;
            }
        }
        while (i < s.size() && s[i] == ' ')
            i++;
        if (i < s.size() && s[i] == '!') {
            c.neg = true;
            i++;
        }
        if (i >= s.size()) {
            err = "missing command";
            return false;
        }
        c.cmd = s[i++];
        switch (c.cmd) {
            case 's':
            case 'y': {
                if (i >= s.size()) {
                    err = "unterminated s command";
                    return false;
                }
                const char d = s[i++];
                if (!sedPart(s, i, d, c.re, c.cmd == 'y') || !sedPart(s, i, d, c.rep, true)) {
                    err = std::string("unterminated ") + c.cmd + " command";
                    return false;
                }
                if (c.cmd == 'y') {
                    if (c.re.size() != c.rep.size()) {
                        err = "y: strings of different length";
                        return false;
                    }
                    break;
                }
                if (!ere)
                    c.re = breToEre(c.re);
                while (i < s.size() && !strchr(";\n}", s[i]) && !isspace(uint8_t(s[i]))) {
                    const char f = s[i++];
                    if (f == 'g')
                        c.g = true;
                    else if (f == 'i' || f == 'I')
                        c.ic = true;
                    else if (f == 'p')
                        c.print = true;
                    else if (isdigit(uint8_t(f)))
                        c.nth = f - '0';
                    else {
                        err = std::string("unknown option to s: ") + f;
                        return false;
                    }
                }
                break;
            }
            case 'a':
            case 'i':
            case 'c': {
                if (i < s.size() && s[i] == '\\')
                    i++;
                while (i < s.size() && (s[i] == ' ' || s[i] == '\n'))
                    i++;
                const size_t e = s.find_first_of(";\n", i);
                c.text = s.substr(i, e == std::string::npos ? std::string::npos : e - i);
                i = e == std::string::npos ? s.size() : e;
                break;
            }
            case 'p':
            case 'd':
            case 'q':
            case '=':
            case 'P':
                break;
            default:
                err = std::string("unknown command: ") + c.cmd;
                return false;
        }
        cmds.push_back(c);
    }
}

std::string sedSubst(const SedCmd& c, const std::string& line, bool& did) {
    std::string r;
    size_t pos = 0;
    int count = 0;
    did = false;
    while (pos <= line.size()) {
        size_t s, e;
        if (!reFind(c.re, line, pos, c.ic, s, e))
            break;
        r.append(line, pos, s - pos);
        count++;
        if (count >= c.nth) {
            for (size_t k = 0; k < c.rep.size(); k++) {
                if (c.rep[k] == '\\' && k + 1 < c.rep.size()) {
                    r += c.rep[++k];
                } else if (c.rep[k] == '&') {
                    r.append(line, s, e - s);
                } else {
                    r += c.rep[k];
                }
            }
            did = true;
        } else {
            r.append(line, s, e - s);
        }
        if (e == s) { // порожній збіг — крок на символ
            if (s < line.size())
                r += line[s];
            pos = s + 1;
        } else {
            pos = e;
        }
        if (did && !c.g)
            break;
    }
    if (pos <= line.size())
        r.append(line, pos, std::string::npos);
    return r;
}

bool sedMatch(const SedAddr& a, long n, bool last, const std::string& line) {
    switch (a.kind) {
        case 'n': return n == a.n;
        case '$': return last;
        case '/': return reMatch(a.re, line, false);
    }
    return true;
}

// Виконати скрипт над рядками; false — q (вихід)
void sedRun(std::vector<SedCmd>& cmds, const std::vector<std::string>& in, bool quiet, std::string& out) {
    for (SedCmd& c : cmds)
        c.inRange = false;
    for (size_t li = 0; li < in.size(); li++) {
        std::string line = in[li];
        const long n = long(li) + 1;
        const bool last = li + 1 == in.size();
        bool deleted = false, quit = false;
        std::string before, after;
        for (SedCmd& c : cmds) {
            bool sel;
            if (!c.a1.kind) {
                sel = true;
            } else if (!c.a2.kind) {
                sel = sedMatch(c.a1, n, last, line);
            } else if (c.inRange) {
                sel = true;
                if ((c.a2.kind == 'n' && n >= c.a2.n) || sedMatch(c.a2, n, last, line))
                    c.inRange = false;
            } else {
                sel = sedMatch(c.a1, n, last, line);
                if (sel)
                    c.inRange = !(c.a2.kind == 'n' && c.a2.n <= n);
            }
            if (sel == c.neg)
                continue;
            switch (c.cmd) {
                case 's': {
                    bool did;
                    line = sedSubst(c, line, did);
                    if (did && c.print)
                        out += line + "\n";
                    break;
                }
                case 'y':
                    for (char& ch : line) {
                        const size_t k = c.re.find(ch);
                        if (k != std::string::npos)
                            ch = c.rep[k];
                    }
                    break;
                case 'p':
                case 'P':
                    out += line + "\n";
                    break;
                case 'd':
                    deleted = true;
                    break;
                case '=':
                    out += std::to_string(n) + "\n";
                    break;
                case 'a':
                    after += c.text + "\n";
                    break;
                case 'i':
                    out += c.text + "\n";
                    break;
                case 'c':
                    if (!c.a2.kind || !c.inRange)
                        out += c.text + "\n";
                    deleted = true;
                    break;
                case 'q':
                    quit = true;
                    break;
            }
            if (deleted || quit)
                break;
        }
        if (!deleted && !quiet)
            out += line + "\n";
        out += after;
        if (quit)
            return;
    }
}

// sed [-n] [-E] [-i] [-e SCRIPT]... SCRIPT [FILE...]
void cmdSed(Shell& sh, const Args& a) {
    bool quiet = false, ere = false, inPlace = false;
    std::string script;
    bool haveScript = false;
    Args files;
    for (size_t i = 1; i < a.size(); i++) {
        const std::string& s = a[i];
        if (s == "-n")
            quiet = true;
        else if (s == "-E" || s == "-r")
            ere = true;
        else if (s == "-i")
            inPlace = true;
        else if (s == "-e" && i + 1 < a.size()) {
            script += (haveScript ? "\n" : "") + a[++i];
            haveScript = true;
        } else if (s.size() > 1 && s[0] == '-' && s.find_first_not_of("nErie", 1) == std::string::npos) {
            for (char f : s.substr(1)) {
                quiet |= f == 'n';
                ere |= f == 'E' || f == 'r';
                inPlace |= f == 'i';
            }
        } else if (!haveScript) {
            script = s;
            haveScript = true;
        } else {
            files.push_back(s);
        }
    }
    if (!haveScript) {
        usage(sh, a);
        return;
    }
    std::vector<SedCmd> cmds;
    std::string err;
    if (!sedParse(script, cmds, ere, err)) {
        sh.fail("sed: %s\n", err.c_str());
        return;
    }
    if (inPlace) {
        if (files.empty()) {
            sh.fail("sed: -i needs a file\n");
            return;
        }
        for (const std::string& f : files) {
            std::string data, out;
            if (!readAll(sh, f, data))
                return;
            sedRun(cmds, toLines(data), quiet, out);
            FILE* w = fs::open(sh.resolve(f), "wb");
            if (!w) {
                sh.fail("sed: %s: can't write\n", f.c_str());
                return;
            }
            fwrite(out.data(), 1, out.size(), w);
            fclose(w);
        }
        return;
    }
    std::string data, out;
    if (files.empty())
        files.push_back("");
    for (const std::string& f : files)
        if (!readAll(sh, f, data))
            return;
    sedRun(cmds, toLines(data), quiet, out);
    sh.o().print(out);
}

// ---------------------------------------------------------------- awk

struct AVal {
    std::string s;
    double n = 0;
    enum { Str, Num, StrNum } t = Str;
    AVal() = default;
    explicit AVal(double v) : n(v), t(Num) {
    }
    explicit AVal(std::string v, bool strnum = false) : s(std::move(v)), t(strnum ? StrNum : Str) {
        if (strnum) {
            char* e;
            const char* p = s.c_str();
            while (isspace(uint8_t(*p)))
                p++;
            n = strtod(p, &e);
            while (isspace(uint8_t(*e)))
                e++;
            if (e == p || *e)
                t = Str;
        }
    }
};

std::string numStr(double v) {
    char b[48];
    if (v == double((long long)v) && fabs(v) < 1e16)
        snprintf(b, sizeof b, "%lld", (long long)v);
    else
        snprintf(b, sizeof b, "%.6g", v);
    return b;
}

double toNum(const AVal& v) {
    return v.t == AVal::Str ? strtod(v.s.c_str(), nullptr) : v.n;
}
std::string toStr(const AVal& v) {
    return v.t == AVal::Num ? numStr(v.n) : v.s;
}
bool toBool(const AVal& v) {
    if (v.t == AVal::Num)
        return v.n != 0;
    if (v.t == AVal::StrNum)
        return v.n != 0;
    return !v.s.empty();
}

enum Tok {
    T_EOF, T_NL, T_NUM, T_STR, T_ERE, T_NAME, T_FUNC, T_BEGIN, T_END, T_IF, T_ELSE, T_WHILE, T_DO, T_FOR, T_IN,
    T_PRINT, T_PRINTF, T_NEXT, T_EXIT, T_BREAK, T_CONTINUE, T_DELETE, T_GETLINE, T_RETURN, T_PUNCT
};

struct AExpr {
    enum K { Num, Str, Ere, Var, Field, Index, Assign, Cond, Or, And, In, Match, Bin, Cat, Neg, Not, Plus, PreInc,
             PostInc, Call, Group } k;
    double num = 0;
    std::string s; // строка / ім'я / оператор / функція
    std::vector<std::unique_ptr<AExpr>> a;
};
using EP = std::unique_ptr<AExpr>;

struct AStmt {
    enum K { Expr, Print, Printf, If, While, Do, For, ForIn, Block, Next, Exit, Break, Continue, Delete } k;
    std::vector<EP> e;
    std::vector<std::unique_ptr<AStmt>> b;
    std::string var, arr;
};
using SP = std::unique_ptr<AStmt>;

struct ARule {
    int kind = 0; // 0 — шаблон (або нема), 1 — BEGIN, 2 — END
    EP pat, pat2;
    bool range = false, inRange = false;
    SP body; // nullptr — print $0
};

class Awk {
public:
    Shell& sh;
    std::string err;
    std::vector<ARule> rules;
    std::map<std::string, AVal> vars;
    std::map<std::string, std::map<std::string, AVal>> arrays;
    std::string rec;
    std::vector<std::string> fields; // $1..
    long nr = 0;
    enum Flow { F_NONE, F_NEXT, F_EXIT, F_BREAK, F_CONTINUE } flow = F_NONE;
    int exitCode = 0;
    std::string out;

    explicit Awk(Shell& sh) : sh(sh) {
        vars["FS"] = AVal(std::string(" "));
        vars["OFS"] = AVal(std::string(" "));
        vars["ORS"] = AVal(std::string("\n"));
        vars["SUBSEP"] = AVal(std::string("\x1c"));
    }

    // ---- лексер
    const char* p = nullptr;
    Tok tok = T_EOF;
    std::string tv; // текст токена
    double tn = 0;
    bool lastOperand = false;

    void next() {
        for (;;) {
            while (*p == ' ' || *p == '\t' || *p == '\r')
                p++;
            if (*p == '\\' && p[1] == '\n') {
                p += 2;
                continue;
            }
            if (*p == '#') {
                while (*p && *p != '\n')
                    p++;
                continue;
            }
            break;
        }
        const bool wasOperand = lastOperand;
        lastOperand = false;
        tv.clear();
        if (!*p) {
            tok = T_EOF;
            return;
        }
        if (*p == '\n' || *p == ';') {
            tok = T_NL;
            tv = *p++;
            return;
        }
        if (isdigit(uint8_t(*p)) || (*p == '.' && isdigit(uint8_t(p[1])))) {
            char* e;
            tn = strtod(p, &e);
            p = e;
            tok = T_NUM;
            lastOperand = true;
            return;
        }
        if (*p == '"') {
            p++;
            while (*p && *p != '"') {
                if (*p == '\\' && p[1]) {
                    p++;
                    const char c = *p++;
                    tv += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
                    continue;
                }
                tv += *p++;
            }
            if (*p)
                p++;
            tok = T_STR;
            lastOperand = true;
            return;
        }
        if (*p == '/' && !wasOperand) {
            p++;
            while (*p && *p != '/') {
                if (*p == '\\' && p[1] == '/') {
                    tv += '/';
                    p += 2;
                    continue;
                }
                if (*p == '\\' && p[1]) {
                    tv += *p++;
                }
                tv += *p++;
            }
            if (*p)
                p++;
            tok = T_ERE;
            lastOperand = true;
            return;
        }
        if (isalpha(uint8_t(*p)) || *p == '_') {
            while (isalnum(uint8_t(*p)) || *p == '_')
                tv += *p++;
            static const struct {
                const char* w;
                Tok t;
            } kw[] = {{"BEGIN", T_BEGIN}, {"END", T_END}, {"if", T_IF}, {"else", T_ELSE}, {"while", T_WHILE},
                      {"do", T_DO}, {"for", T_FOR}, {"in", T_IN}, {"print", T_PRINT}, {"printf", T_PRINTF},
                      {"next", T_NEXT}, {"exit", T_EXIT}, {"break", T_BREAK}, {"continue", T_CONTINUE},
                      {"delete", T_DELETE}, {"getline", T_GETLINE}, {"return", T_RETURN}};
            for (const auto& k : kw)
                if (tv == k.w) {
                    tok = k.t;
                    return;
                }
            static const char* const fn[] = {"length", "substr", "index", "split", "sub", "gsub", "match",
                                             "sprintf", "tolower", "toupper", "int", "sqrt", "exp", "log",
                                             "sin", "cos", "atan2", "rand", "srand", nullptr};
            for (int i = 0; fn[i]; i++)
                if (tv == fn[i]) {
                    tok = T_FUNC;
                    lastOperand = tv == "length"; // length без дужок
                    return;
                }
            tok = T_NAME;
            lastOperand = true;
            return;
        }
        static const char* const ops[] = {"+=", "-=", "*=", "/=", "%=", "^=", "==", "<=", ">=", "!=", "++", "--",
                                          "&&", "||", ">>", "!~", nullptr};
        for (int i = 0; ops[i]; i++)
            if (p[0] == ops[i][0] && p[1] == ops[i][1]) {
                tv = ops[i];
                p += 2;
                tok = T_PUNCT;
                lastOperand = tv == "++" || tv == "--";
                return;
            }
        tv = *p++;
        tok = T_PUNCT;
        lastOperand = tv == ")" || tv == "]" || tv == "$";
        if (tv == "$")
            lastOperand = false;
    }

    bool is(const char* s) const {
        return tok == T_PUNCT && tv == s;
    }
    bool expect(const char* s) {
        if (!is(s)) {
            if (err.empty())
                err = std::string("expected '") + s + "' near '" + tv + "'";
            return false;
        }
        next();
        return true;
    }
    void skipNl() {
        while (tok == T_NL)
            next();
    }
    void optNl() {
        while (tok == T_NL && tv == "\n")
            next();
    }

    EP mk(AExpr::K k) {
        EP e(new AExpr());
        e->k = k;
        return e;
    }
    EP mk(AExpr::K k, EP x, const std::string& s = "") {
        EP e = mk(k);
        e->s = s;
        e->a.push_back(std::move(x));
        return e;
    }
    EP mk(AExpr::K k, EP x, EP y, const std::string& s = "") {
        EP e = mk(k, std::move(x), s);
        e->a.push_back(std::move(y));
        return e;
    }

    // ---- вирази (noGt — у print: '>' не порівняння; noIn — у for(...) ініціалізації)
    bool noGt = false;

    EP expr() {
        return ternary();
    }
    EP ternary() {
        EP c = orExpr();
        if (is("?")) {
            next();
            optNl();
            EP a = ternary();
            optNl();
            if (!expect(":"))
                return nullptr;
            optNl();
            EP b = ternary();
            EP e = mk(AExpr::Cond, std::move(c), std::move(a));
            e->a.push_back(std::move(b));
            return e;
        }
        if (is("=") || is("+=") || is("-=") || is("*=") || is("/=") || is("%=") || is("^=")) {
            if (!c || (c->k != AExpr::Var && c->k != AExpr::Field && c->k != AExpr::Index)) {
                err = "assignment to non-variable";
                return nullptr;
            }
            const std::string op = tv;
            next();
            optNl();
            EP v = ternary();
            return mk(AExpr::Assign, std::move(c), std::move(v), op);
        }
        return c;
    }
    EP orExpr() {
        EP l = andExpr();
        while (is("||")) {
            next();
            optNl();
            l = mk(AExpr::Or, std::move(l), andExpr());
        }
        return l;
    }
    EP andExpr() {
        EP l = inExpr();
        while (is("&&")) {
            next();
            optNl();
            l = mk(AExpr::And, std::move(l), inExpr());
        }
        return l;
    }
    EP inExpr() {
        EP l = matchExpr();
        while (tok == T_IN) {
            next();
            if (tok != T_NAME) {
                err = "expected array after in";
                return nullptr;
            }
            EP e = mk(AExpr::In, std::move(l), tv);
            next();
            l = std::move(e);
        }
        return l;
    }
    EP matchExpr() {
        EP l = cmpExpr();
        while (is("~") || is("!~")) {
            const std::string op = tv;
            next();
            l = mk(AExpr::Match, std::move(l), cmpExpr(), op);
        }
        return l;
    }
    EP cmpExpr() {
        EP l = catExpr();
        if (is("<") || is("<=") || is("==") || is("!=") || is(">=") || (is(">") && !noGt)) {
            const std::string op = tv;
            next();
            l = mk(AExpr::Bin, std::move(l), catExpr(), op);
        }
        return l;
    }
    bool startsOperand() const {
        return tok == T_NUM || tok == T_STR || tok == T_ERE || tok == T_NAME || tok == T_FUNC || is("$") ||
               is("(") || is("!") || is("-") || is("+") || is("++") || is("--");
    }
    EP catExpr() {
        EP l = addExpr();
        while (l && (tok == T_NUM || tok == T_STR || tok == T_ERE || tok == T_NAME || tok == T_FUNC || is("$") ||
                     is("(") || is("!") || is("++") || is("--")) && err.empty()) {
            if (is("!")) // a !b — не конкатенація з !~
                break;
            l = mk(AExpr::Cat, std::move(l), addExpr());
        }
        return l;
    }
    EP addExpr() {
        EP l = mulExpr();
        while (is("+") || is("-")) {
            const std::string op = tv;
            next();
            l = mk(AExpr::Bin, std::move(l), mulExpr(), op);
        }
        return l;
    }
    EP mulExpr() {
        EP l = unary();
        while (is("*") || is("/") || is("%")) {
            const std::string op = tv;
            next();
            l = mk(AExpr::Bin, std::move(l), unary(), op);
        }
        return l;
    }
    EP unary() {
        if (is("!")) {
            next();
            return mk(AExpr::Not, unary());
        }
        if (is("-")) {
            next();
            return mk(AExpr::Neg, unary());
        }
        if (is("+")) {
            next();
            return mk(AExpr::Plus, unary());
        }
        return power();
    }
    EP power() {
        EP b = incdec();
        if (is("^")) {
            next();
            return mk(AExpr::Bin, std::move(b), unary(), "^");
        }
        return b;
    }
    EP incdec() {
        if (is("++") || is("--")) {
            const std::string op = tv;
            next();
            return mk(AExpr::PreInc, primary(), op);
        }
        EP e = primary();
        if (e && (e->k == AExpr::Var || e->k == AExpr::Field || e->k == AExpr::Index) && (is("++") || is("--"))) {
            const std::string op = tv;
            next();
            return mk(AExpr::PostInc, std::move(e), op);
        }
        return e;
    }
    EP primary() {
        if (!err.empty())
            return nullptr;
        if (tok == T_NUM) {
            EP e = mk(AExpr::Num);
            e->num = tn;
            next();
            return e;
        }
        if (tok == T_STR) {
            EP e = mk(AExpr::Str);
            e->s = tv;
            next();
            return e;
        }
        if (tok == T_ERE) {
            EP e = mk(AExpr::Ere);
            e->s = tv;
            next();
            return e;
        }
        if (is("$")) {
            next();
            return mk(AExpr::Field, incdec());
        }
        if (is("(")) {
            next();
            const bool g = noGt;
            noGt = false;
            EP e = expr();
            if (is(",")) { // (a, b) in arr
                EP grp = mk(AExpr::Group, std::move(e));
                while (is(",")) {
                    next();
                    grp->a.push_back(expr());
                }
                noGt = g;
                if (!expect(")"))
                    return nullptr;
                return grp;
            }
            noGt = g;
            if (!expect(")"))
                return nullptr;
            return mk(AExpr::Group, std::move(e));
        }
        if (tok == T_FUNC) {
            EP e = mk(AExpr::Call);
            e->s = tv;
            next();
            if (is("(")) {
                next();
                const bool g = noGt;
                noGt = false;
                if (!is(")")) {
                    e->a.push_back(expr());
                    while (is(",")) {
                        next();
                        optNl();
                        e->a.push_back(expr());
                    }
                }
                noGt = g;
                if (!expect(")"))
                    return nullptr;
            } else if (e->s != "length") {
                err = "expected ( after " + e->s;
                return nullptr;
            }
            return e;
        }
        if (tok == T_NAME) {
            const std::string name = tv;
            next();
            if (is("[")) {
                next();
                EP e = mk(AExpr::Index);
                e->s = name;
                e->a.push_back(expr());
                while (is(",")) {
                    next();
                    e->a.push_back(expr());
                }
                if (!expect("]"))
                    return nullptr;
                return e;
            }
            EP e = mk(AExpr::Var);
            e->s = name;
            return e;
        }
        if (tok == T_GETLINE) {
            err = "getline is not supported";
            return nullptr;
        }
        err = "syntax error near '" + (tok == T_EOF ? std::string("end") : tv) + "'";
        return nullptr;
    }

    // ---- оператори
    void endStmt() {
        if (tok == T_NL)
            next();
        else if (!is("}") && tok != T_EOF && err.empty())
            err = "syntax error near '" + tv + "'";
    }

    SP stmt() {
        SP s(new AStmt());
        if (is("{")) {
            next();
            s->k = AStmt::Block;
            for (;;) {
                skipNl();
                if (is("}") || tok == T_EOF || !err.empty())
                    break;
                s->b.push_back(stmt());
            }
            expect("}");
            return s;
        }
        switch (tok) {
            case T_IF: {
                next();
                s->k = AStmt::If;
                if (!expect("("))
                    return s;
                s->e.push_back(expr());
                if (!expect(")"))
                    return s;
                skipNl();
                s->b.push_back(stmt());
                const char* save = p;
                const Tok st = tok;
                const std::string sv = tv;
                skipNl();
                if (tok == T_ELSE) {
                    next();
                    skipNl();
                    s->b.push_back(stmt());
                } else if (st == T_NL) { // вернути роздільник
                    p = save;
                    tok = st;
                    tv = sv;
                }
                return s;
            }
            case T_WHILE:
                next();
                s->k = AStmt::While;
                if (!expect("("))
                    return s;
                s->e.push_back(expr());
                if (!expect(")"))
                    return s;
                if (tok == T_NL && tv == ";") { // while (...);
                    next();
                    s->b.push_back(SP(new AStmt{AStmt::Block, {}, {}, "", ""}));
                    return s;
                }
                skipNl();
                s->b.push_back(stmt());
                return s;
            case T_DO:
                next();
                s->k = AStmt::Do;
                skipNl();
                s->b.push_back(stmt());
                skipNl();
                if (tok != T_WHILE) {
                    err = "expected while after do";
                    return s;
                }
                next();
                if (!expect("("))
                    return s;
                s->e.push_back(expr());
                expect(")");
                endStmt();
                return s;
            case T_FOR: {
                next();
                if (!expect("("))
                    return s;
                // for (k in arr)
                const char* save = p;
                const Tok st = tok;
                const std::string sv = tv;
                const bool lo = lastOperand;
                if (tok == T_NAME) {
                    const std::string var = tv;
                    next();
                    if (tok == T_IN) {
                        next();
                        if (tok == T_NAME) {
                            s->k = AStmt::ForIn;
                            s->var = var;
                            s->arr = tv;
                            next();
                            if (!expect(")"))
                                return s;
                            skipNl();
                            s->b.push_back(stmt());
                            return s;
                        }
                    }
                    p = save;
                    tok = st;
                    tv = sv;
                    lastOperand = lo;
                }
                s->k = AStmt::For;
                s->e.push_back(tok == T_NL ? nullptr : expr());
                if (!(tok == T_NL && tv == ";")) {
                    err = "expected ; in for";
                    return s;
                }
                next();
                s->e.push_back(tok == T_NL ? nullptr : expr());
                if (!(tok == T_NL && tv == ";")) {
                    err = "expected ; in for";
                    return s;
                }
                next();
                s->e.push_back(is(")") ? nullptr : expr());
                if (!expect(")"))
                    return s;
                skipNl();
                s->b.push_back(stmt());
                return s;
            }
            case T_PRINT:
            case T_PRINTF: {
                s->k = tok == T_PRINT ? AStmt::Print : AStmt::Printf;
                next();
                noGt = true;
                if (!is("}") && tok != T_NL && tok != T_EOF && !is(">") && !is(">>") && !is("|")) {
                    bool paren = false;
                    if (is("(")) { // print (a, b) — список у дужках
                        const char* save = p;
                        const Tok st = tok;
                        const std::string sv = tv;
                        next();
                        noGt = false;
                        EP first = expr();
                        if (is(",") || is(")")) {
                            s->e.push_back(std::move(first));
                            while (is(",")) {
                                next();
                                s->e.push_back(expr());
                            }
                            if (is(")")) {
                                next();
                                paren = true;
                                if (startsOperand() || is("?") || is("~")) { // (a) b — це вираз
                                    paren = false;
                                    s->e.clear();
                                }
                            }
                        }
                        noGt = true;
                        if (!paren) {
                            p = save;
                            tok = st;
                            tv = sv;
                            s->e.clear();
                            err.clear();
                        }
                    }
                    if (!paren) {
                        s->e.push_back(expr());
                        while (is(",")) {
                            next();
                            optNl();
                            s->e.push_back(expr());
                        }
                    }
                }
                noGt = false;
                if (is(">") || is(">>") || is("|")) {
                    err = "output redirection in awk is not supported (redirect the whole command)";
                    return s;
                }
                endStmt();
                return s;
            }
            case T_NEXT:
                next();
                s->k = AStmt::Next;
                endStmt();
                return s;
            case T_EXIT:
                next();
                s->k = AStmt::Exit;
                if (tok != T_NL && !is("}") && tok != T_EOF)
                    s->e.push_back(expr());
                endStmt();
                return s;
            case T_BREAK:
            case T_CONTINUE:
                s->k = tok == T_BREAK ? AStmt::Break : AStmt::Continue;
                next();
                endStmt();
                return s;
            case T_DELETE:
                next();
                s->k = AStmt::Delete;
                if (tok != T_NAME) {
                    err = "expected array after delete";
                    return s;
                }
                s->arr = tv;
                next();
                if (is("[")) {
                    next();
                    s->e.push_back(expr());
                    while (is(",")) {
                        next();
                        s->e.push_back(expr());
                    }
                    expect("]");
                }
                endStmt();
                return s;
            default:
                if (tok == T_NL) { // порожній оператор
                    next();
                    s->k = AStmt::Block;
                    return s;
                }
                s->k = AStmt::Expr;
                s->e.push_back(expr());
                endStmt();
                return s;
        }
    }

    bool parse(const std::string& prog) {
        p = prog.c_str();
        next();
        for (;;) {
            skipNl();
            if (tok == T_EOF || !err.empty())
                break;
            ARule r;
            if (tok == T_BEGIN || tok == T_END) {
                r.kind = tok == T_BEGIN ? 1 : 2;
                next();
            } else if (!is("{")) {
                r.pat = expr();
                if (is(",")) {
                    next();
                    r.pat2 = expr();
                    r.range = true;
                }
            }
            if (is("{"))
                r.body = stmt();
            else if (r.kind) {
                err = "BEGIN/END need { }";
                return false;
            }
            rules.push_back(std::move(r));
        }
        return err.empty();
    }

    // ---- виконання
    void setRecord(const std::string& r) {
        rec = r;
        fields.clear();
        const std::string fs = toStr(vars["FS"]);
        if (fs == " ") {
            size_t i = 0;
            while (i < r.size()) {
                while (i < r.size() && isspace(uint8_t(r[i])))
                    i++;
                if (i >= r.size())
                    break;
                size_t e = i;
                while (e < r.size() && !isspace(uint8_t(r[e])))
                    e++;
                fields.push_back(r.substr(i, e - i));
                i = e;
            }
        } else if (!r.empty()) {
            splitBy(r, fs, fields);
        }
    }

    void splitBy(const std::string& r, const std::string& fs, std::vector<std::string>& out) {
        if (fs.size() == 1 && fs != " ") {
            size_t p0 = 0;
            for (;;) {
                const size_t e = r.find(fs[0], p0);
                out.push_back(r.substr(p0, e == std::string::npos ? std::string::npos : e - p0));
                if (e == std::string::npos)
                    break;
                p0 = e + 1;
            }
            return;
        }
        size_t p0 = 0, s, e;
        while (p0 <= r.size() && reFind(fs, r, p0, false, s, e) && e > s) {
            out.push_back(r.substr(p0, s - p0));
            p0 = e;
        }
        out.push_back(r.substr(p0));
    }

    void rebuild() {
        const std::string ofs = toStr(vars["OFS"]);
        rec.clear();
        for (size_t i = 0; i < fields.size(); i++)
            rec += (i ? ofs : "") + fields[i];
    }

    AVal getVar(const std::string& n) {
        if (n == "NF")
            return AVal(double(fields.size()));
        if (n == "NR" || n == "FNR")
            return AVal(double(nr));
        auto it = vars.find(n);
        return it == vars.end() ? AVal() : it->second;
    }

    void setVar(const std::string& n, const AVal& v) {
        if (n == "NF") {
            fields.resize(size_t(std::max(0.0, toNum(v))));
            rebuild();
            return;
        }
        if (n == "NR") {
            nr = long(toNum(v));
            return;
        }
        vars[n] = v;
    }

    AVal getField(long i) {
        if (i == 0)
            return AVal(rec, true);
        if (i < 0 || size_t(i) > fields.size())
            return AVal(std::string(), true);
        return AVal(fields[size_t(i - 1)], true);
    }

    void setField(long i, const std::string& v) {
        if (i == 0) {
            setRecord(v);
            return;
        }
        if (i < 0)
            return;
        if (size_t(i) > fields.size())
            fields.resize(size_t(i));
        fields[size_t(i - 1)] = v;
        rebuild();
    }

    std::string key(AExpr& e) {
        std::string k;
        const std::string sep = toStr(getVar("SUBSEP"));
        for (size_t i = 0; i < e.a.size(); i++)
            k += (i ? sep : "") + toStr(eval(*e.a[i]));
        return k;
    }

    AVal getL(AExpr& e) {
        switch (e.k) {
            case AExpr::Var: return getVar(e.s);
            case AExpr::Field: return getField(long(toNum(eval(*e.a[0]))));
            case AExpr::Index: return arrays[e.s][key(e)];
            default: return eval(e);
        }
    }

    void setL(AExpr& e, const AVal& v) {
        switch (e.k) {
            case AExpr::Var: setVar(e.s, v); break;
            case AExpr::Field: setField(long(toNum(eval(*e.a[0]))), toStr(v)); break;
            case AExpr::Index: arrays[e.s][key(e)] = v; break;
            default: break;
        }
    }

    std::string regexOf(AExpr& e) {
        return e.k == AExpr::Ere ? e.s : toStr(eval(e));
    }

    static int cmp(const AVal& a, const AVal& b) {
        if (a.t != AVal::Str && b.t != AVal::Str) {
            const double x = toNum(a), y = toNum(b);
            return x < y ? -1 : x > y ? 1 : 0;
        }
        const std::string x = toStr(a), y = toStr(b);
        return x < y ? -1 : x > y ? 1 : 0;
    }

    std::string format(const std::string& f, const std::vector<AVal>& args, size_t from) {
        std::string r;
        size_t ai = from;
        for (size_t i = 0; i < f.size(); i++) {
            if (f[i] != '%') {
                r += f[i];
                continue;
            }
            if (i + 1 < f.size() && f[i + 1] == '%') {
                r += '%';
                i++;
                continue;
            }
            std::string spec = "%";
            size_t j = i + 1;
            while (j < f.size() && strchr("-+ #0", f[j]))
                spec += f[j++];
            while (j < f.size() && (isdigit(uint8_t(f[j])) || f[j] == '.' || f[j] == '*')) {
                if (f[j] == '*') {
                    spec += std::to_string(ai < args.size() ? int(toNum(args[ai++])) : 0);
                    j++;
                } else {
                    spec += f[j++];
                }
            }
            if (j >= f.size())
                break;
            const char c = f[j];
            const AVal v = ai < args.size() ? args[ai++] : AVal();
            char b[512];
            if (strchr("dixXou", c)) {
                spec += "ll";
                spec += c == 'i' ? 'd' : c;
                snprintf(b, sizeof b, spec.c_str(), (long long)toNum(v));
            } else if (strchr("eEfgG", c)) {
                spec += c;
                snprintf(b, sizeof b, spec.c_str(), toNum(v));
            } else if (c == 'c') {
                spec += 'c';
                const std::string s = toStr(v);
                snprintf(b, sizeof b, spec.c_str(), v.t == AVal::Num ? int(v.n) : (s.empty() ? 0 : s[0]));
            } else {
                spec += 's';
                snprintf(b, sizeof b, spec.c_str(), toStr(v).c_str());
            }
            r += b;
            i = j;
        }
        return r;
    }

    // sub/gsub: заміна в target; кількість
    int subst(const std::string& re, const std::string& rep, AExpr* target, bool global) {
        const std::string t = target ? toStr(getL(*target)) : rec;
        std::string r;
        size_t pos = 0;
        int n = 0;
        while (pos <= t.size()) {
            size_t s, e;
            if (!reFind(re, t, pos, false, s, e))
                break;
            r.append(t, pos, s - pos);
            for (size_t k = 0; k < rep.size(); k++) {
                if (rep[k] == '\\' && k + 1 < rep.size() && (rep[k + 1] == '&' || rep[k + 1] == '\\'))
                    r += rep[++k];
                else if (rep[k] == '&')
                    r.append(t, s, e - s);
                else
                    r += rep[k];
            }
            n++;
            if (e == s) {
                if (s < t.size())
                    r += t[s];
                pos = s + 1;
            } else {
                pos = e;
            }
            if (!global)
                break;
        }
        if (!n)
            return 0;
        if (pos <= t.size())
            r.append(t, pos, std::string::npos);
        if (target)
            setL(*target, AVal(r));
        else
            setRecord(r);
        return n;
    }

    AVal call(AExpr& e) {
        const std::string& f = e.s;
        const size_t n = e.a.size();
        auto arg = [&](size_t i) { return i < n ? eval(*e.a[i]) : AVal(); };
        if (f == "length") {
            if (n && e.a[0]->k == AExpr::Var && arrays.count(e.a[0]->s))
                return AVal(double(arrays[e.a[0]->s].size()));
            const std::string s = n ? toStr(arg(0)) : rec;
            size_t c = 0;
            for (unsigned char ch : s)
                c += (ch & 0xC0) != 0x80;
            return AVal(double(c));
        }
        if (f == "substr") {
            const std::string s = toStr(arg(0));
            double m = floor(toNum(arg(1)) + 0.5);
            double len = n > 2 ? floor(toNum(arg(2)) + 0.5) : 1e18;
            double st = m < 1 ? 1 : m;
            double en = n > 2 ? m + len : 1e18;
            if (en > double(s.size()) + 1)
                en = double(s.size()) + 1;
            if (en <= st)
                return AVal(std::string());
            return AVal(s.substr(size_t(st - 1), size_t(en - st)));
        }
        if (f == "index") {
            const size_t p0 = toStr(arg(0)).find(toStr(arg(1)));
            return AVal(p0 == std::string::npos ? 0.0 : double(p0 + 1));
        }
        if (f == "split") {
            if (n < 2 || e.a[1]->k != AExpr::Var) {
                err = "split: second argument must be an array";
                return AVal();
            }
            std::vector<std::string> parts;
            const std::string s = toStr(arg(0));
            const std::string fs = n > 2 ? regexOf(*e.a[2]) : toStr(vars["FS"]);
            if (fs == " ") {
                const std::string save = rec;
                std::vector<std::string> sf = fields;
                setRecord(s);
                parts = fields;
                rec = save;
                fields = sf;
            } else if (!s.empty()) {
                splitBy(s, fs, parts);
            }
            auto& arr = arrays[e.a[1]->s];
            arr.clear();
            for (size_t i = 0; i < parts.size(); i++)
                arr[std::to_string(i + 1)] = AVal(parts[i], true);
            return AVal(double(parts.size()));
        }
        if (f == "sub" || f == "gsub") {
            if (n < 2)
                return AVal(0.0);
            return AVal(double(subst(regexOf(*e.a[0]), toStr(arg(1)), n > 2 ? e.a[2].get() : nullptr, f == "gsub")));
        }
        if (f == "match") {
            size_t s, en;
            const std::string t = toStr(arg(0));
            const bool ok = n > 1 && reFind(regexOf(*e.a[1]), t, 0, false, s, en);
            vars["RSTART"] = AVal(ok ? double(s + 1) : 0.0);
            vars["RLENGTH"] = AVal(ok ? double(en - s) : -1.0);
            return AVal(ok ? double(s + 1) : 0.0);
        }
        if (f == "sprintf") {
            std::vector<AVal> v;
            for (size_t i = 0; i < n; i++)
                v.push_back(arg(i));
            return AVal(n ? format(toStr(v[0]), v, 1) : std::string());
        }
        if (f == "tolower" || f == "toupper") {
            std::string s = toStr(arg(0));
            for (char& c : s)
                c = char(f == "tolower" ? tolower(uint8_t(c)) : toupper(uint8_t(c)));
            return AVal(s);
        }
        const double x = toNum(arg(0));
        if (f == "int")
            return AVal(x < 0 ? ceil(x) : floor(x));
        if (f == "sqrt")
            return AVal(sqrt(x));
        if (f == "exp")
            return AVal(exp(x));
        if (f == "log")
            return AVal(log(x));
        if (f == "sin")
            return AVal(sin(x));
        if (f == "cos")
            return AVal(cos(x));
        if (f == "atan2")
            return AVal(atan2(x, toNum(arg(1))));
        if (f == "rand")
            return AVal(double(rand()) / (double(RAND_MAX) + 1));
        if (f == "srand") {
            srand(n ? unsigned(x) : nilka::os::millis());
            return AVal(0.0);
        }
        return AVal();
    }

    AVal eval(AExpr& e) {
        switch (e.k) {
            case AExpr::Num: return AVal(e.num);
            case AExpr::Str: return AVal(e.s);
            case AExpr::Ere: return AVal(reMatch(e.s, rec, false) ? 1.0 : 0.0);
            case AExpr::Var: return getVar(e.s);
            case AExpr::Field: return getField(long(toNum(eval(*e.a[0]))));
            case AExpr::Index: return arrays[e.s][key(e)];
            case AExpr::Group:
                if (e.a.size() == 1)
                    return eval(*e.a[0]);
                return AVal(key(e));
            case AExpr::Assign: {
                AVal v = eval(*e.a[1]);
                if (e.s != "=") {
                    const double a = toNum(getL(*e.a[0])), b = toNum(v);
                    double r = 0;
                    switch (e.s[0]) {
                        case '+': r = a + b; break;
                        case '-': r = a - b; break;
                        case '*': r = a * b; break;
                        case '/': r = b ? a / b : 0; break;
                        case '%': r = b ? fmod(a, b) : 0; break;
                        case '^': r = pow(a, b); break;
                    }
                    v = AVal(r);
                }
                setL(*e.a[0], v);
                return v;
            }
            case AExpr::Cond: return toBool(eval(*e.a[0])) ? eval(*e.a[1]) : eval(*e.a[2]);
            case AExpr::Or: return AVal(toBool(eval(*e.a[0])) || toBool(eval(*e.a[1])) ? 1.0 : 0.0);
            case AExpr::And: return AVal(toBool(eval(*e.a[0])) && toBool(eval(*e.a[1])) ? 1.0 : 0.0);
            case AExpr::In: {
                const std::string k = e.a[0]->k == AExpr::Group ? key(*e.a[0]) : toStr(eval(*e.a[0]));
                auto it = arrays.find(e.s);
                return AVal(it != arrays.end() && it->second.count(k) ? 1.0 : 0.0);
            }
            case AExpr::Match: {
                const bool m = reMatch(regexOf(*e.a[1]), toStr(eval(*e.a[0])), false);
                return AVal((m != (e.s == "!~")) ? 1.0 : 0.0);
            }
            case AExpr::Cat: return AVal(toStr(eval(*e.a[0])) + toStr(eval(*e.a[1])));
            case AExpr::Neg: return AVal(-toNum(eval(*e.a[0])));
            case AExpr::Plus: return AVal(toNum(eval(*e.a[0])));
            case AExpr::Not: return AVal(toBool(eval(*e.a[0])) ? 0.0 : 1.0);
            case AExpr::PreInc:
            case AExpr::PostInc: {
                const double old = toNum(getL(*e.a[0]));
                const double nv = old + (e.s == "++" ? 1 : -1);
                setL(*e.a[0], AVal(nv));
                return AVal(e.k == AExpr::PreInc ? nv : old);
            }
            case AExpr::Call: return call(e);
            case AExpr::Bin: {
                const AVal a = eval(*e.a[0]), b = eval(*e.a[1]);
                const std::string& op = e.s;
                if (op == "<") return AVal(cmp(a, b) < 0 ? 1.0 : 0.0);
                if (op == "<=") return AVal(cmp(a, b) <= 0 ? 1.0 : 0.0);
                if (op == ">") return AVal(cmp(a, b) > 0 ? 1.0 : 0.0);
                if (op == ">=") return AVal(cmp(a, b) >= 0 ? 1.0 : 0.0);
                if (op == "==") return AVal(cmp(a, b) == 0 ? 1.0 : 0.0);
                if (op == "!=") return AVal(cmp(a, b) != 0 ? 1.0 : 0.0);
                const double x = toNum(a), y = toNum(b);
                switch (op[0]) {
                    case '+': return AVal(x + y);
                    case '-': return AVal(x - y);
                    case '*': return AVal(x * y);
                    case '/':
                        if (!y) {
                            err = "division by zero";
                            return AVal(0.0);
                        }
                        return AVal(x / y);
                    case '%':
                        if (!y) {
                            err = "division by zero in %";
                            return AVal(0.0);
                        }
                        return AVal(fmod(x, y));
                    case '^': return AVal(pow(x, y));
                }
                return AVal();
            }
        }
        return AVal();
    }

    void exec(AStmt& s) {
        if (flow != F_NONE || !err.empty())
            return;
        switch (s.k) {
            case AStmt::Expr:
                if (s.e[0])
                    eval(*s.e[0]);
                break;
            case AStmt::Print: {
                const std::string ofs = toStr(vars["OFS"]);
                if (s.e.empty())
                    out += rec;
                for (size_t i = 0; i < s.e.size(); i++) {
                    const AVal v = eval(*s.e[i]);
                    out += (i ? ofs : "") + (v.t == AVal::Num ? numStr(v.n) : v.s);
                }
                out += toStr(vars["ORS"]);
                break;
            }
            case AStmt::Printf: {
                std::vector<AVal> v;
                for (auto& x : s.e)
                    v.push_back(eval(*x));
                if (!v.empty())
                    out += format(toStr(v[0]), v, 1);
                break;
            }
            case AStmt::If:
                if (toBool(eval(*s.e[0])))
                    exec(*s.b[0]);
                else if (s.b.size() > 1)
                    exec(*s.b[1]);
                break;
            case AStmt::While:
            case AStmt::Do:
                if (s.k == AStmt::Do)
                    goto body;
                while (toBool(eval(*s.e[0]))) {
                body:
                    exec(*s.b[0]);
                    if (loopFlow() || stopped(sh) || !err.empty())
                        break;
                    if (s.k == AStmt::Do && !toBool(eval(*s.e[0])))
                        break;
                }
                break;
            case AStmt::For:
                if (s.e[0])
                    eval(*s.e[0]);
                while (!s.e[1] || toBool(eval(*s.e[1]))) {
                    exec(*s.b[0]);
                    if (loopFlow() || stopped(sh) || !err.empty())
                        break;
                    if (s.e[2])
                        eval(*s.e[2]);
                }
                break;
            case AStmt::ForIn: {
                std::vector<std::string> keys;
                for (const auto& kv : arrays[s.arr])
                    keys.push_back(kv.first);
                for (const std::string& k : keys) {
                    setVar(s.var, AVal(k, true));
                    exec(*s.b[0]);
                    if (loopFlow() || !err.empty())
                        break;
                }
                break;
            }
            case AStmt::Block:
                for (auto& b : s.b) {
                    exec(*b);
                    if (flow != F_NONE || !err.empty())
                        break;
                }
                break;
            case AStmt::Next: flow = F_NEXT; break;
            case AStmt::Exit:
                if (!s.e.empty())
                    exitCode = int(toNum(eval(*s.e[0])));
                flow = F_EXIT;
                break;
            case AStmt::Break: flow = F_BREAK; break;
            case AStmt::Continue: flow = F_CONTINUE; break;
            case AStmt::Delete:
                if (s.e.empty()) {
                    arrays[s.arr].clear();
                } else {
                    std::string k;
                    const std::string sep = toStr(getVar("SUBSEP"));
                    for (size_t i = 0; i < s.e.size(); i++)
                        k += (i ? sep : "") + toStr(eval(*s.e[i]));
                    arrays[s.arr].erase(k);
                }
                break;
        }
    }

    // Після тіла циклу: true — вийти
    bool loopFlow() {
        if (flow == F_BREAK) {
            flow = F_NONE;
            return true;
        }
        if (flow == F_CONTINUE)
            flow = F_NONE;
        return flow != F_NONE;
    }

    void flush() {
        if (!out.empty()) {
            sh.o().print(out);
            out.clear();
        }
    }

    void record(const std::string& line) {
        nr++;
        setRecord(line);
        for (ARule& r : rules) {
            if (r.kind)
                continue;
            bool sel = true;
            if (r.range) {
                if (r.inRange) {
                    if (toBool(eval(*r.pat2)))
                        r.inRange = false;
                } else if (toBool(eval(*r.pat))) {
                    r.inRange = !toBool(eval(*r.pat2));
                } else {
                    sel = false;
                }
            } else if (r.pat) {
                sel = toBool(eval(*r.pat));
            }
            if (!sel)
                continue;
            if (r.body)
                exec(*r.body);
            else
                out += rec + toStr(vars["ORS"]);
            if (flow == F_NEXT) {
                flow = F_NONE;
                break;
            }
            if (flow != F_NONE || !err.empty())
                break;
        }
        if (out.size() > 4096)
            flush();
    }
};

// awk [-F FS] [-v VAR=VAL]... 'PROGRAM' [FILE...]
void cmdAwk(Shell& sh, const Args& a) {
    Awk awk(sh);
    std::string prog;
    bool have = false;
    Args files;
    for (size_t i = 1; i < a.size(); i++) {
        const std::string& s = a[i];
        if (!have && s.compare(0, 2, "-F") == 0) {
            std::string fs = s.size() > 2 ? s.substr(2) : (i + 1 < a.size() ? a[++i] : " ");
            if (fs == "\\t" || fs == "t")
                fs = "\t";
            awk.vars["FS"] = AVal(fs);
        } else if (!have && s == "-v" && i + 1 < a.size()) {
            const std::string kv = a[++i];
            const size_t eq = kv.find('=');
            if (eq != std::string::npos)
                awk.vars[kv.substr(0, eq)] = AVal(kv.substr(eq + 1), true);
        } else if (!have) {
            prog = s;
            have = true;
        } else {
            files.push_back(s);
        }
    }
    if (!have) {
        usage(sh, a);
        return;
    }
    if (!awk.parse(prog)) {
        sh.fail("awk: %s\n", awk.err.c_str());
        return;
    }
    for (ARule& r : awk.rules)
        if (r.kind == 1 && r.body && awk.flow == Awk::F_NONE)
            awk.exec(*r.body);
    bool needInput = false;
    for (ARule& r : awk.rules)
        needInput |= r.kind != 1;
    if (awk.flow == Awk::F_NONE && needInput && awk.err.empty()) {
        if (files.empty())
            files.push_back("");
        for (const std::string& f : files) {
            const size_t eq = f.find('=');
            if (eq != std::string::npos && eq > 0 && f.find('/') == std::string::npos) { // VAR=VAL між файлами
                awk.vars[f.substr(0, eq)] = AVal(f.substr(eq + 1), true);
                continue;
            }
            Input in;
            if (!in.open(sh, f))
                return;
            awk.vars["FILENAME"] = AVal(f);
            std::string line;
            while (in.getline(line) && awk.flow == Awk::F_NONE && awk.err.empty() && !stopped(sh))
                awk.record(line);
            if (awk.flow != Awk::F_NONE)
                break;
        }
    }
    if (awk.flow == Awk::F_EXIT || awk.flow == Awk::F_NONE) {
        awk.flow = Awk::F_NONE;
        for (ARule& r : awk.rules)
            if (r.kind == 2 && r.body && awk.flow == Awk::F_NONE && awk.err.empty())
                awk.exec(*r.body);
    }
    awk.flush();
    if (!awk.err.empty()) {
        sh.fail("awk: %s\n", awk.err.c_str());
        return;
    }
    sh.status = awk.exitCode;
}

// ---------------------------------------------------------------- diff

void cmdDiff(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "U");
    if (o.rest.size() != 2) {
        usage(sh, a);
        return;
    }
    const int ctx = o.value('U').empty() ? 3 : atoi(o.value('U').c_str());
    std::string da, db;
    if (!readAll(sh, o.rest[0], da) || !readAll(sh, o.rest[1], db))
        return;
    const std::vector<std::string> A = toLines(da), B = toLines(db);
    // спільні початок і кінець — без DP
    size_t pre = 0;
    while (pre < A.size() && pre < B.size() && A[pre] == B[pre])
        pre++;
    size_t suf = 0;
    while (suf < A.size() - pre && suf < B.size() - pre && A[A.size() - 1 - suf] == B[B.size() - 1 - suf])
        suf++;
    const size_t n = A.size() - pre - suf, m = B.size() - pre - suf;
    if ((n + 1) * (m + 1) > 4000000) {
        sh.fail("diff: files too different (%u x %u changed lines)\n", unsigned(n), unsigned(m));
        return;
    }
    // LCS: L[i][j] — для суфіксів A[pre+i..], B[pre+j..]
    std::vector<uint32_t> L((n + 1) * (m + 1), 0);
    auto at = [&](size_t i, size_t j) -> uint32_t& { return L[i * (m + 1) + j]; };
    for (size_t i = n; i-- > 0;)
        for (size_t j = m; j-- > 0;)
            at(i, j) = A[pre + i] == B[pre + j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
    struct Op {
        char c;
        size_t ia, ib;
    };
    std::vector<Op> ops;
    for (size_t i = 0; i < pre; i++)
        ops.push_back({' ', i, i});
    size_t i = 0, j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && A[pre + i] == B[pre + j]) {
            ops.push_back({' ', pre + i, pre + j});
            i++;
            j++;
        } else if (i < n && (j >= m || at(i + 1, j) >= at(i, j + 1))) {
            ops.push_back({'-', pre + i, pre + j}); // спершу видалені, потім додані
            i++;
        } else {
            ops.push_back({'+', pre + i, pre + j});
            j++;
        }
    }
    for (size_t k = 0; k < suf; k++)
        ops.push_back({' ', A.size() - suf + k, B.size() - suf + k});
    bool any = false;
    for (const Op& op : ops)
        any |= op.c != ' ';
    if (!any) {
        sh.status = 0;
        return;
    }
    Output& out = sh.o();
    const bool color = !sh.piped;
    out.printf("--- %s\n+++ %s\n", o.rest[0].c_str(), o.rest[1].c_str());
    size_t k = 0;
    while (k < ops.size()) {
        while (k < ops.size() && ops[k].c == ' ')
            k++;
        if (k >= ops.size())
            break;
        size_t start = k >= size_t(ctx) ? k - size_t(ctx) : 0;
        // кінець ханка: зміни, між якими не більше 2*ctx спільних рядків
        size_t end = k;
        size_t last = k;
        while (end < ops.size()) {
            if (ops[end].c != ' ')
                last = end;
            else if (end - last > size_t(2 * ctx))
                break;
            end++;
        }
        end = std::min(ops.size(), last + 1 + size_t(ctx));
        size_t la = 0, lb = 0;
        for (size_t q = start; q < end; q++) {
            la += ops[q].c != '+';
            lb += ops[q].c != '-';
        }
        const size_t sa = ops[start].ia + (la ? 1 : 0), sb = ops[start].ib + (lb ? 1 : 0);
        out.printf("%s@@ -%u,%u +%u,%u @@%s\n", color ? "\x1b[36m" : "", unsigned(sa), unsigned(la),
                   unsigned(sb), unsigned(lb), color ? "\x1b[0m" : "");
        for (size_t q = start; q < end; q++) {
            const Op& op = ops[q];
            const std::string& t = op.c == '+' ? B[op.ib] : A[op.ia];
            if (color && op.c != ' ')
                out.printf("%s%c%s\x1b[0m\n", op.c == '+' ? "\x1b[32m" : "\x1b[31m", op.c, t.c_str());
            else
                out.printf("%c%s\n", op.c, t.c_str());
        }
        k = end;
    }
    sh.status = 1;
}

// ---------------------------------------------------------------- хеші, base64

void hashCmd(Shell& sh, const Args& a, bool sha) {
    const Opts o = parseOpts(a);
    for (const std::string& f : inputs(o)) {
        std::string d;
        if (!readAll(sh, f, d))
            continue;
        uint8_t h[32];
        if (sha)
            nilka::crypto::sha256(d.data(), d.size(), h);
        else
            nilka::crypto::md5(d.data(), d.size(), h);
        sh.o().printf("%s  %s\n", nilka::crypto::toHex(h, sha ? 32 : 16).c_str(), f.empty() ? "-" : f.c_str());
    }
}

void cmdMd5(Shell& sh, const Args& a) {
    hashCmd(sh, a, false);
}

void cmdSha256(Shell& sh, const Args& a) {
    hashCmd(sh, a, true);
}

void cmdCksum(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    for (const std::string& f : inputs(o)) {
        Input in;
        if (!in.open(sh, f))
            continue;
        uint32_t c = 0;
        size_t total = 0, n;
        char b[1024];
        while ((n = in.read(b, sizeof b)) > 0) {
            c = nilka::crypto::crc32(b, n, c);
            total += n;
        }
        sh.o().printf("%08x %u %s\n", unsigned(c), unsigned(total), f.empty() ? "-" : f.c_str());
    }
}

void cmdBase64(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    std::string d;
    if (!readAll(sh, o.rest.empty() ? "" : o.rest[0], d))
        return;
    if (o.has('d')) {
        std::string clean, r;
        for (char c : d)
            if (!isspace(uint8_t(c)))
                clean += c;
        if (!nilka::crypto::base64Decode(clean, r)) {
            sh.fail("base64: invalid input\n");
            return;
        }
        sh.o().print(r);
        return;
    }
    const std::string e = nilka::crypto::base64Encode(d.data(), d.size());
    for (size_t i = 0; i < e.size(); i += 76)
        sh.o().print(e.substr(i, 76) + "\n");
}

// ---------------------------------------------------------------- du, stat, ln

std::string human(uint64_t b) {
    char s[24];
    if (b < 1024)
        snprintf(s, sizeof s, "%u", unsigned(b));
    else if (b < 1024 * 1024)
        snprintf(s, sizeof s, "%.1fK", b / 1024.0);
    else if (b < 1024ull * 1024 * 1024)
        snprintf(s, sizeof s, "%.1fM", b / 1048576.0);
    else
        snprintf(s, sizeof s, "%.1fG", b / 1073741824.0);
    return s;
}

uint64_t duWalk(Shell& sh, const std::string& path, const std::string& shown, const Opts& o, int depth) {
    fs::Entry e;
    if (!fs::stat(path, e))
        return 0;
    if (!e.dir) {
        if (o.has('a') || depth == 0)
            sh.o().printf("%s\t%s\n", o.has('h') ? human(e.size).c_str() : std::to_string((e.size + 1023) / 1024).c_str(),
                          shown.c_str());
        return e.size;
    }
    uint64_t total = 0;
    std::vector<fs::Entry> items;
    fs::list(path, items);
    for (const fs::Entry& c : items) {
        if (stopped(sh))
            break;
        const std::string sub = shown == "/" ? "/" + c.name : shown + "/" + c.name;
        total += duWalk(sh, path == "/" ? "/" + c.name : path + "/" + c.name, sub, o, depth + 1);
    }
    if (!o.has('s') || depth == 0)
        sh.o().printf("%s\t%s\n", o.has('h') ? human(total).c_str() : std::to_string((total + 1023) / 1024).c_str(),
                      shown.c_str());
    return total;
}

void cmdDu(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    const Args paths = o.rest.empty() ? Args{"."} : o.rest;
    for (const std::string& p : paths)
        duWalk(sh, sh.resolve(p), p, o, 0);
}

void cmdStat(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++) {
        const std::string p = sh.resolve(a[i]);
        fs::Entry e;
        if (!fs::stat(p, e)) {
            sh.fail("stat: %s: no such file or directory\n", a[i].c_str());
            continue;
        }
        sh.o().printf("  File: %s\n", p.c_str());
        if (e.dir) {
            sh.o().printf("  Type: directory%s\n", fs::isMountPoint(p) ? " (mount point)" : "");
        } else {
            sh.o().printf("  Size: %llu (%s)\n", (unsigned long long)e.size, human(e.size).c_str());
            if (fs::isLink(p))
                sh.o().printf("  Type: link -> %s\n", fs::readLink(p).c_str());
            else
                sh.o().printf("  Type: regular file\n");
        }
        const std::string real = fs::real(p);
        if (real != p)
            sh.o().printf("  Real: %s%s\n", real.c_str(), fs::readOnly(p) ? " (read-only)" : "");
    }
}

// ln -s TARGET [LINK] — ярлик .link (як на робочому столі)
void cmdLn(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    if (!o.has('s') || o.rest.empty() || o.rest.size() > 2) {
        sh.fail("usage: ln -s TARGET [LINK]  (links are .link files)\n");
        return;
    }
    const std::string target = sh.resolve(o.rest[0]);
    fs::Entry e;
    if (!fs::stat(target, e))
        sh.o().printf("ln: warning: %s does not exist\n", o.rest[0].c_str());
    std::string made;
    if (o.rest.size() == 1 || isDir(sh.resolve(o.rest[1]))) {
        made = fs::makeLink(o.rest.size() == 1 ? sh.cwd : sh.resolve(o.rest[1]), target);
    } else {
        std::string p = sh.resolve(o.rest[1]);
        if (p.size() < 5 || p.compare(p.size() - 5, 5, ".link") != 0)
            p += ".link";
        if (FILE* f = fs::open(p, "wb")) {
            fprintf(f, "%s\n", target.c_str());
            fclose(f);
            made = p;
        }
    }
    if (made.empty())
        sh.fail("ln: can't create link\n");
    else
        sh.o().printf("%s -> %s\n", made.c_str(), target.c_str());
}

// ---------------------------------------------------------------- watch, time, yes, rev

void cmdWatch(Shell& sh, const Args& a) {
    size_t i = 1;
    double every = 2;
    if (i + 1 < a.size() && a[i] == "-n") {
        every = atof(a[i + 1].c_str());
        i += 2;
    }
    if (i >= a.size()) {
        usage(sh, a);
        return;
    }
    if (every < 0.1)
        every = 0.1;
    const std::string cmd = joinArgs(a, i);
    while (!stopped(sh)) {
        sh.o().printf("\x1b[H\x1b[2JEvery %.1fs: %s\n\n", every, cmd.c_str());
        sh.runLine(cmd);
        const uint32_t t0 = nilka::os::millis();
        while (nilka::os::millis() - t0 < uint32_t(every * 1000) && !stopped(sh))
            nilka::os::sleepMs(50);
    }
}

void cmdTime(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    const uint32_t t0 = nilka::os::millis();
    sh.runLine(joinArgs(a, 1));
    const int st = sh.status;
    sh.err().printf("real %.3fs\n", (nilka::os::millis() - t0) / 1000.0);
    sh.status = st;
}

void cmdYes(Shell& sh, const Args& a) {
    const std::string s = (a.size() > 1 ? joinArgs(a, 1) : "y") + "\n";
    for (long n = 0; !stopped(sh); n++) {
        if (sh.piped && n >= 10000) // конвеєр виконується стадіями — без межі не закінчився б
            break;
        sh.o().print(s);
        if (!sh.piped && (n & 63) == 63)
            nilka::os::sleepMs(1);
    }
}

void cmdRev(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    for (const std::string& f : inputs(o)) {
        Input in;
        if (!in.open(sh, f))
            continue;
        std::string line;
        while (in.getline(line)) {
            std::string r;
            for (size_t i = line.size(); i > 0;) {
                const size_t p = prevChar(line, i);
                r.append(line, p, i - p);
                i = p;
            }
            sh.o().print(r + "\n");
        }
    }
}

// printf FORMAT [ARG...] — \n \t \\ \0NNN, %s %d %i %x %X %o %u %c %f %e %g %%; формат повторюється, поки є аргументи
void cmdPrintf(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    std::string f;
    const std::string& src = a[1];
    for (size_t i = 0; i < src.size(); i++) {
        if (src[i] != '\\' || i + 1 >= src.size()) {
            f += src[i];
            continue;
        }
        const char c = src[++i];
        switch (c) {
            case 'n': f += '\n'; break;
            case 't': f += '\t'; break;
            case 'r': f += '\r'; break;
            case 'e': f += '\x1b'; break;
            case 'a': f += '\a'; break;
            case '0': {
                int v = 0, k = 0;
                while (k < 3 && i + 1 < src.size() && src[i + 1] >= '0' && src[i + 1] <= '7') {
                    v = v * 8 + (src[++i] - '0');
                    k++;
                }
                f += char(v);
                break;
            }
            default: f += c;
        }
    }
    Awk fmt(sh);
    std::vector<AVal> args;
    for (size_t i = 2; i < a.size(); i++)
        args.push_back(AVal(a[i], true));
    size_t used = 0;
    do {
        // скільки аргументів бере формат
        size_t need = 0;
        for (size_t i = 0; i < f.size(); i++)
            if (f[i] == '%') {
                if (i + 1 < f.size() && f[i + 1] == '%') {
                    i++;
                    continue;
                }
                need++;
            }
        std::vector<AVal> part(args.begin() + long(std::min(used, args.size())), args.end());
        sh.o().print(fmt.format(f, part, 0));
        used += need;
        if (!need)
            break;
    } while (used < args.size());
}

} // namespace

extern const Command MORE_COMMANDS[] = {
    {"printf", "printf FORMAT [ARG...]", cmdPrintf},
    {"sed", "sed [-n] [-E] [-i] [-e SCRIPT] SCRIPT [FILE...]  (s/re/to/gip, p, d, q, =, a/i/c, y; N,$,/re/ addr)",
     cmdSed},
    {"awk", "awk [-F SEP] [-v X=Y] 'PROGRAM' [FILE...]", cmdAwk},
    {"less", "less [FILE]  (q, space/b, j/k, g/G, /search, n)", cmdLess},
    {"more", "more [FILE]", cmdLess},
    {"diff", "diff [-U N] FILE1 FILE2  (unified)", cmdDiff},
    {"md5sum", "md5sum [FILE...]", cmdMd5},
    {"sha256sum", "sha256sum [FILE...]", cmdSha256},
    {"cksum", "cksum [FILE...]  (CRC32)", cmdCksum},
    {"base64", "base64 [-d] [FILE]", cmdBase64},
    {"du", "du [-s] [-a] [-h] [PATH...]", cmdDu},
    {"stat", "stat PATH...", cmdStat},
    {"ln", "ln -s TARGET [LINK]  (.link shortcut)", cmdLn},
    {"watch", "watch [-n SEC] COMMAND...", cmdWatch},
    {"time", "time COMMAND...", cmdTime},
    {"yes", "yes [TEXT]", cmdYes},
    {"rev", "rev [FILE...]", cmdRev},
    {"edit", "edit FILE  (^S save, ^X exit, ^K/^U cut/paste, ^F find, ^G line)", cmdEdit},
    {"nano", "nano FILE", cmdEdit},
};
extern const size_t MORE_COMMANDS_COUNT = sizeof(MORE_COMMANDS) / sizeof(MORE_COMMANDS[0]);

} // namespace shell
