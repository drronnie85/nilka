// Текстові утиліти й пошук (для конвеєрів): cat head tail wc grep sort uniq cut tr tee xargs find seq
// basename dirname test/[ true false read. Читають файли-операнди або stdin (конвеєр, < файл).
#include <ctype.h>
#include <string.h>

#include <algorithm>
#include <deque>

#include "cmdutil.h"

namespace shell {

namespace fs = nilka::fs;

namespace {

// ---------------------------------------------------------------- шаблони

bool eqc(unsigned char a, unsigned char b, bool ic) {
    return a == b || (ic && tolower(a) == tolower(b));
}

bool classEscape(char e, unsigned char c, bool& handled) {
    handled = true;
    switch (e) {
        case 'd': return isdigit(c);
        case 'D': return !isdigit(c);
        case 'w': return isalnum(c) || c == '_' || c >= 0x80;
        case 'W': return !(isalnum(c) || c == '_' || c >= 0x80);
        case 's': return isspace(c);
        case 'S': return !isspace(c);
        default: handled = false; return false;
    }
}

// Довжина атома: символ, '.', \x, [...]
size_t atomLen(const char* re) {
    if (re[0] == '\\' && re[1])
        return 2;
    if (re[0] == '[') {
        const char* p = re + 1;
        if (*p == '^')
            p++;
        if (*p == ']')
            p++;
        while (*p && *p != ']') {
            if (*p == '\\' && p[1])
                p++;
            p++;
        }
        return *p ? size_t(p - re + 1) : 1;
    }
    return 1;
}

bool atomMatch(const char* re, size_t len, unsigned char c, bool ic) {
    if (!c)
        return false;
    if (len == 1)
        return re[0] == '.' || eqc(uint8_t(re[0]), c, ic);
    if (re[0] == '\\') {
        bool h;
        const bool m = classEscape(re[1], c, h);
        if (h)
            return m;
        const char e = re[1] == 't' ? '\t' : re[1] == 'n' ? '\n' : re[1];
        return eqc(uint8_t(e), c, ic);
    }
    const char* p = re + 1;
    const char* end = re + len - 1;
    bool neg = false, m = false;
    if (*p == '^') {
        neg = true;
        p++;
    }
    while (p < end) {
        if (*p == '\\' && p + 1 < end) {
            bool h;
            if (classEscape(p[1], c, h))
                m = true;
            else if (!h && eqc(uint8_t(p[1]), c, ic))
                m = true;
            p += 2;
        } else if (p + 2 < end && p[1] == '-') {
            const unsigned char a = uint8_t(p[0]), b = uint8_t(p[2]);
            if ((c >= a && c <= b) || (ic && tolower(c) >= tolower(a) && tolower(c) <= tolower(b)))
                m = true;
            p += 3;
        } else {
            if (eqc(uint8_t(*p), c, ic))
                m = true;
            p++;
        }
    }
    return m != neg;
}

// Кінець збігу re з початку t (жадібно); nullptr — немає
const char* matchEnd(const char* re, const char* t, bool ic) {
    if (!*re)
        return t;
    if (re[0] == '$' && !re[1])
        return *t ? nullptr : t;
    const size_t L = atomLen(re);
    const char q = re[L];
    if (q == '*' || q == '+' || q == '?') {
        const char* rest = re + L + 1;
        size_t n = 0;
        while (t[n] && atomMatch(re, L, uint8_t(t[n]), ic) && (q != '?' || n < 1))
            n++;
        const size_t min = q == '+' ? 1 : 0;
        for (;;) {
            if (n >= min)
                if (const char* e = matchEnd(rest, t + n, ic))
                    return e;
            if (n == 0)
                return nullptr;
            n--;
        }
    }
    if (*t && atomMatch(re, L, uint8_t(*t), ic))
        return matchEnd(re + L, t + 1, ic);
    return nullptr;
}

bool matchHere(const char* re, const char* t, bool ic) {
    return matchEnd(re, t, ic) != nullptr;
}

// Регулярний вираз (. * + ? [] ^ $ | \d \w \s) — є збіг десь у рядку
bool reSearch(const std::string& re, const std::string& text, bool ic) {
    // альтернативи верхнього рівня
    size_t from = 0;
    int depth = 0;
    for (size_t i = 0; i <= re.size(); i++) {
        if (i < re.size()) {
            if (re[i] == '\\') {
                i++;
                continue;
            }
            if (re[i] == '[')
                depth = 1;
            else if (re[i] == ']')
                depth = 0;
            if (re[i] != '|' || depth)
                continue;
        }
        const std::string alt = re.substr(from, i - from);
        from = i + 1;
        if (!alt.empty() && alt[0] == '^') {
            if (matchHere(alt.c_str() + 1, text.c_str(), ic))
                return true;
            continue;
        }
        const char* t = text.c_str();
        do {
            if (matchHere(alt.c_str(), t, ic))
                return true;
        } while (*t++);
    }
    return false;
}

} // namespace

// Перший збіг re у text від from: [s, e). Для sed/awk (cmd_more.cpp)
bool reFind(const std::string& re, const std::string& text, size_t from, bool ic, size_t& s, size_t& e) {
    std::vector<std::string> alts;
    size_t a = 0;
    int depth = 0;
    for (size_t i = 0; i <= re.size(); i++) {
        if (i < re.size()) {
            if (re[i] == '\\') {
                i++;
                continue;
            }
            if (re[i] == '[')
                depth = 1;
            else if (re[i] == ']')
                depth = 0;
            if (re[i] != '|' || depth)
                continue;
        }
        alts.push_back(re.substr(a, i - a));
        a = i + 1;
    }
    for (size_t p = from; p <= text.size(); p++) {
        for (const std::string& alt : alts) {
            const char* r = alt.c_str();
            if (*r == '^') {
                if (p != 0)
                    continue;
                r++;
            }
            if (const char* end = matchEnd(r, text.c_str() + p, ic)) {
                s = p;
                e = size_t(end - text.c_str());
                return true;
            }
        }
    }
    return false;
}

bool reMatch(const std::string& re, const std::string& text, bool ic) {
    return reSearch(re, text, ic);
}

namespace {

std::string lower(std::string s) {
    for (char& c : s)
        c = char(tolower(uint8_t(c)));
    return s;
}

// Шаблон імен файлів: * ? [...]
bool glob(const char* p, const char* s, bool ic) {
    while (*p) {
        if (*p == '*') {
            while (*p == '*')
                p++;
            if (!*p)
                return true;
            for (; *s; s++)
                if (glob(p, s, ic))
                    return true;
            return false;
        }
        if (!*s)
            return false;
        if (*p == '?') {
            p++;
            s++;
            continue;
        }
        const size_t L = *p == '[' ? atomLen(p) : *p == '\\' && p[1] ? 2 : 1;
        if (L == 1 ? !eqc(uint8_t(*p), uint8_t(*s), ic) : !atomMatch(p, L, uint8_t(*s), ic))
            return false;
        p += L;
        s++;
    }
    return !*s;
}

std::string quote(const std::string& s) {
    std::string r = "'";
    for (char c : s)
        r += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return r + "'";
}

// ---------------------------------------------------------------- команди

void cmdCat(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    for (const std::string& name : inputs(o)) {
        Input in;
        if (!in.open(sh, name))
            continue;
        char buf[512];
        size_t n;
        while ((n = in.read(buf, sizeof(buf))) > 0) {
            sh.o().write(buf, n);
            if (sh.interrupted && sh.interrupted())
                return;
        }
    }
}

void cmdHead(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "nc");
    const int lines = o.n < 0 ? 10 : o.n;
    const long bytes = o.has('c') ? atol(o.value('c').c_str()) : -1; // -c N — перші N байтів (/dev/urandom)
    for (const std::string& name : inputs(o)) {
        Input in;
        if (!in.open(sh, name))
            continue;
        if (bytes >= 0) {
            char b[512];
            for (long left = bytes; left > 0;) {
                const size_t k = in.read(b, size_t(left) < sizeof(b) ? size_t(left) : sizeof(b));
                if (k == 0)
                    break;
                sh.o().write(b, k);
                left -= long(k);
            }
            continue;
        }
        std::string l;
        for (int i = 0; i < lines && in.getline(l); i++)
            sh.o().print(l + "\n");
    }
}

void cmdTail(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "nc");
    const size_t lines = o.n < 0 ? 10 : size_t(o.n);
    const std::string name = o.rest.empty() ? "" : o.rest[0];
    long bytes = o.has('c') ? atol(o.value('c').c_str()) : -1; // -c N, -Nc — останні N байтів
    for (const std::string& s : a)
        if (s.size() > 2 && s[0] == '-' && isdigit(uint8_t(s[1])) && s.back() == 'c')
            bytes = atol(s.c_str() + 1);
    Input in;
    if (!in.open(sh, name))
        return;
    if (bytes >= 0) {
        std::string end;
        char b[512];
        size_t k;
        while ((k = in.read(b, sizeof(b))) > 0) {
            end.append(b, k);
            if (end.size() > size_t(bytes))
                end.erase(0, end.size() - size_t(bytes));
        }
        sh.o().write(end.data(), end.size());
        return;
    }
    std::deque<std::string> last;
    std::string l;
    while (in.getline(l)) {
        last.push_back(l);
        if (last.size() > lines)
            last.pop_front();
    }
    for (const std::string& s : last)
        sh.o().print(s + "\n");
    // -f: стежити за файлом, поки не ^C
    if (o.has('f') && in.file()) {
        FILE* f = in.file();
        long pos = ftell(f);
        const std::string path = sh.resolve(name);
        while (!(sh.interrupted && sh.interrupted())) {
            nilka::os::sleepMs(300);
            fs::Entry e;
            if (!fs::stat(path, e))
                continue;
            if (long(e.size) < pos) // файл обрізали / ротація
                pos = 0;
            if (long(e.size) == pos)
                continue;
            FILE* g = fs::open(path, "rb");
            if (!g)
                continue;
            fseek(g, pos, SEEK_SET);
            char buf[512];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), g)) > 0) {
                sh.o().write(buf, n);
                pos += long(n);
            }
            fclose(g);
        }
    }
}

void cmdWc(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    const bool all = !o.has('l') && !o.has('w') && !o.has('c');
    long tl = 0, tw = 0, tb = 0;
    const Args files = inputs(o);
    for (const std::string& name : files) {
        Input in;
        if (!in.open(sh, name))
            continue;
        long lines = 0, words = 0, bytes = 0;
        bool inWord = false;
        char buf[512];
        size_t n;
        while ((n = in.read(buf, sizeof(buf))) > 0)
            for (size_t i = 0; i < n; i++) {
                const char c = buf[i];
                bytes++;
                if (c == '\n')
                    lines++;
                const bool space = c == ' ' || c == '\n' || c == '\t' || c == '\r';
                if (!space && !inWord)
                    words++;
                inWord = !space;
            }
        std::string r;
        char b[24];
        if (all || o.has('l')) {
            snprintf(b, sizeof(b), "%7ld ", lines);
            r += b;
        }
        if (all || o.has('w')) {
            snprintf(b, sizeof(b), "%7ld ", words);
            r += b;
        }
        if (all || o.has('c')) {
            snprintf(b, sizeof(b), "%7ld ", bytes);
            r += b;
        }
        if (name.empty()) { // stdin: як GNU — одне число без вирівнювання
            const bool one = !all && (o.has('l') + o.has('w') + o.has('c')) == 1;
            if (one)
                r.erase(0, r.find_first_not_of(' '));
            while (!r.empty() && r.back() == ' ')
                r.pop_back();
        }
        sh.o().print(r + name + "\n");
        tl += lines;
        tw += words;
        tb += bytes;
    }
    if (files.size() > 1)
        sh.o().printf("%7ld %7ld %7ld total\n", tl, tw, tb);
}

struct GrepOpts {
    std::string pat;
    bool ic, inv, num, count, names, fixed, quiet, multi;
};

bool grepMatch(const GrepOpts& g, const std::string& line) {
    bool m;
    if (g.fixed)
        m = g.ic ? lower(line).find(g.pat) != std::string::npos : line.find(g.pat) != std::string::npos;
    else
        m = reSearch(g.pat, line, g.ic);
    return m != g.inv;
}

// Кількість збігів у джерелі
long grepOne(Shell& sh, const GrepOpts& g, const std::string& name, Input& in) {
    long n = 0, ln = 0;
    std::string l;
    while (in.getline(l)) {
        ln++;
        if (!grepMatch(g, l))
            continue;
        n++;
        if (g.quiet)
            return n;
        if (g.names) {
            sh.o().print(name + "\n");
            return n;
        }
        if (g.count)
            continue;
        std::string pre = g.multi ? name + ":" : "";
        if (g.num)
            pre += std::to_string(ln) + ":";
        sh.o().print(pre + l + "\n");
        if (sh.interrupted && sh.interrupted())
            break;
    }
    if (g.count)
        sh.o().print((g.multi ? name + ":" : "") + std::to_string(n) + "\n");
    return n;
}

long grepTree(Shell& sh, const GrepOpts& g, const std::string& path, const std::string& shown) {
    if (isDir(path)) {
        std::vector<fs::Entry> list;
        if (!fs::list(path, list))
            return 0;
        long n = 0;
        for (const fs::Entry& e : list)
            n += grepTree(sh, g, fs::join(path, e.name), shown == "." ? e.name : fs::join(shown, e.name));
        return n;
    }
    Input in;
    if (!in.open(sh, shown))
        return 0;
    return grepOne(sh, g, shown, in);
}

void cmdGrep(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "e");
    GrepOpts g{};
    Args files = o.rest;
    if (!o.value('e').empty()) {
        g.pat = o.value('e');
    } else {
        if (files.empty())
            return (void)usage(sh, a);
        g.pat = files[0];
        files.erase(files.begin());
    }
    g.ic = o.has('i');
    g.inv = o.has('v');
    g.num = o.has('n');
    g.count = o.has('c');
    g.names = o.has('l');
    g.fixed = o.has('F');
    g.quiet = o.has('q');
    if (g.fixed && g.ic)
        g.pat = lower(g.pat);
    const bool rec = o.has('r') || o.has('R');
    if (files.empty() && rec)
        files.push_back(".");
    g.multi = files.size() > 1 || rec;
    long n = 0;
    if (files.empty()) {
        Input in;
        if (in.open(sh, ""))
            n = grepOne(sh, g, "(stdin)", in);
    } else {
        for (const std::string& f : files) {
            if (rec)
                n += grepTree(sh, g, sh.resolve(f), f);
            else {
                Input in;
                if (in.open(sh, f))
                    n += grepOne(sh, g, f, in);
            }
        }
    }
    if (sh.status == 0 && n == 0)
        sh.status = 1; // як у grep: нічого не знайдено
}

bool readAll(Shell& sh, const Opts& o, std::vector<std::string>& lines) {
    for (const std::string& name : inputs(o)) {
        Input in;
        if (!in.open(sh, name))
            return false;
        std::string l;
        while (in.getline(l))
            lines.push_back(l);
    }
    return true;
}

// Поле N (з 1) рядка: роздільник sep (0 — пробіли)
std::string field(const std::string& l, int n, char sep) {
    int k = 1;
    size_t i = 0;
    if (!sep)
        while (i < l.size() && isspace(uint8_t(l[i])))
            i++;
    while (i <= l.size()) {
        size_t e = sep ? l.find(sep, i) : i;
        if (!sep)
            while (e < l.size() && !isspace(uint8_t(l[e])))
                e++;
        if (e == std::string::npos)
            e = l.size();
        if (k == n)
            return l.substr(i, e - i);
        k++;
        i = e + 1;
        if (!sep)
            while (i < l.size() && isspace(uint8_t(l[i])))
                i++;
        if (e >= l.size())
            break;
    }
    return "";
}

void cmdSort(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "kt");
    std::vector<std::string> lines;
    if (!readAll(sh, o, lines))
        return;
    const int key = o.value('k').empty() ? 0 : atoi(o.value('k').c_str());
    const char sep = o.value('t').empty() ? 0 : o.value('t')[0];
    const bool num = o.has('n'), fold = o.has('f');
    auto keyOf = [&](const std::string& l) {
        return key > 0 ? field(l, key, sep) : l;
    };
    std::stable_sort(lines.begin(), lines.end(), [&](const std::string& x, const std::string& y) {
        const std::string kx = keyOf(x), ky = keyOf(y);
        if (num)
            return atof(kx.c_str()) < atof(ky.c_str());
        return fold ? lower(kx) < lower(ky) : kx < ky;
    });
    if (o.has('r'))
        std::reverse(lines.begin(), lines.end());
    std::string prev;
    bool first = true;
    for (const std::string& l : lines) {
        if (o.has('u') && !first && keyOf(l) == keyOf(prev))
            continue;
        sh.o().print(l + "\n");
        prev = l;
        first = false;
    }
}

void cmdUniq(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    Input in;
    if (!in.open(sh, o.rest.empty() ? "" : o.rest[0]))
        return;
    const bool ic = o.has('i');
    std::string prev, l;
    long cnt = 0;
    auto flush = [&] {
        if (cnt == 0)
            return;
        if ((o.has('d') && cnt < 2) || (o.has('u') && cnt > 1))
            return;
        if (o.has('c'))
            sh.o().printf("%7ld %s\n", cnt, prev.c_str());
        else
            sh.o().print(prev + "\n");
    };
    while (in.getline(l)) {
        if (cnt && (ic ? lower(l) == lower(prev) : l == prev)) {
            cnt++;
            continue;
        }
        flush();
        prev = l;
        cnt = 1;
    }
    flush();
}

// Список "1,3-5,7-" -> чи входить n
bool inList(const std::string& list, int n) {
    size_t i = 0;
    while (i < list.size()) {
        size_t e = list.find(',', i);
        if (e == std::string::npos)
            e = list.size();
        const std::string part = list.substr(i, e - i);
        const size_t dash = part.find('-');
        if (dash == std::string::npos) {
            if (atoi(part.c_str()) == n)
                return true;
        } else {
            const int lo = dash == 0 ? 1 : atoi(part.substr(0, dash).c_str());
            const int hi = dash + 1 >= part.size() ? 1 << 30 : atoi(part.substr(dash + 1).c_str());
            if (n >= lo && n <= hi)
                return true;
        }
        i = e + 1;
    }
    return false;
}

void cmdCut(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a, "dfc");
    const std::string fields = o.value('f'), chars = o.value('c');
    if (fields.empty() && chars.empty())
        return (void)usage(sh, a);
    const char sep = o.value('d').empty() ? '\t' : o.value('d')[0];
    for (const std::string& name : inputs(o)) {
        Input in;
        if (!in.open(sh, name))
            return;
        std::string l;
        while (in.getline(l)) {
            std::string r;
            if (!chars.empty()) {
                int k = 0;
                for (size_t i = 0; i < l.size();) {
                    size_t len = 1;
                    while (i + len < l.size() && (uint8_t(l[i + len]) & 0xC0) == 0x80)
                        len++;
                    if (inList(chars, ++k))
                        r += l.substr(i, len);
                    i += len;
                }
            } else {
                if (l.find(sep) == std::string::npos) {
                    if (!o.has('s'))
                        sh.o().print(l + "\n");
                    continue;
                }
                int k = 0;
                bool first = true;
                size_t i = 0;
                while (i <= l.size()) {
                    size_t e = l.find(sep, i);
                    if (e == std::string::npos)
                        e = l.size();
                    if (inList(fields, ++k)) {
                        if (!first)
                            r += sep;
                        r += l.substr(i, e - i);
                        first = false;
                    }
                    i = e + 1;
                }
            }
            sh.o().print(r + "\n");
        }
    }
}

// Набір tr: a-z, \n \t \\ — у список байтів
std::string trSet(const std::string& s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '\\' && i + 1 < s.size()) {
            c = s[++i];
            c = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
            r += c;
        } else if (i + 2 < s.size() && s[i + 1] == '-') {
            for (int k = uint8_t(c); k <= uint8_t(s[i + 2]); k++)
                r += char(k);
            i += 2;
        } else {
            r += c;
        }
    }
    return r;
}

void cmdTr(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    if (o.rest.empty() || (!o.has('d') && o.rest.size() < 2))
        return (void)usage(sh, a);
    const std::string s1 = trSet(o.rest[0]), s2 = o.rest.size() > 1 ? trSet(o.rest[1]) : "";
    char map[256];
    bool del[256] = {};
    for (int i = 0; i < 256; i++)
        map[i] = char(i);
    for (size_t i = 0; i < s1.size(); i++) {
        if (o.has('d'))
            del[uint8_t(s1[i])] = true;
        else if (!s2.empty())
            map[uint8_t(s1[i])] = i < s2.size() ? s2[i] : s2.back();
    }
    Input in;
    if (!in.open(sh, ""))
        return;
    char buf[512];
    size_t n;
    while ((n = in.read(buf, sizeof(buf))) > 0) {
        std::string r;
        for (size_t i = 0; i < n; i++)
            if (!del[uint8_t(buf[i])])
                r += map[uint8_t(buf[i])];
        sh.o().print(r);
    }
}

void cmdTee(Shell& sh, const Args& a) {
    const Opts o = parseOpts(a);
    std::vector<FILE*> files;
    for (const std::string& f : o.rest) {
        FILE* fp = fs::open(sh.resolve(f), o.has('a') ? "ab" : "wb");
        if (fp)
            files.push_back(fp);
        else
            sh.fail("tee: %s: can't open\n", f.c_str());
    }
    if (sh.in) {
        sh.o().print(*sh.in);
        for (FILE* f : files)
            fwrite(sh.in->data(), 1, sh.in->size(), f);
    }
    for (FILE* f : files)
        fclose(f);
}

void cmdXargs(Shell& sh, const Args& a) {
    size_t i = 1;
    int per = 0;
    if (i + 1 < a.size() && a[i] == "-n") {
        per = atoi(a[i + 1].c_str());
        i += 2;
    }
    std::string base;
    for (size_t k = i; k < a.size(); k++)
        base += (k > i ? " " : "") + quote(a[k]);
    if (base.empty())
        base = "echo";
    std::vector<std::string> words;
    if (sh.in) {
        std::string w;
        for (char c : *sh.in) {
            if (isspace(uint8_t(c))) {
                if (!w.empty())
                    words.push_back(w);
                w.clear();
            } else {
                w += c;
            }
        }
        if (!w.empty())
            words.push_back(w);
    }
    const std::string* savedIn = sh.in;
    sh.in = nullptr;
    size_t at = 0;
    int worst = 0;
    do {
        std::string line = base;
        const size_t end = per > 0 ? std::min(words.size(), at + size_t(per)) : words.size();
        for (; at < end; at++)
            line += " " + quote(words[at]);
        sh.runLine(line);
        worst = std::max(worst, sh.status);
        if (sh.interrupted && sh.interrupted())
            break;
    } while (at < words.size());
    sh.in = savedIn;
    sh.status = worst;
}

// ---------------------------------------------------------------- find

struct FindTest {
    enum Kind { Name, IName, Type, Size, Empty, Path } kind;
    bool neg;
    std::string s;
    long long n;
    int cmp; // -1 менше, 0 рівно, 1 більше
};

struct Find {
    std::vector<FindTest> tests;
    int maxDepth = 1 << 30, minDepth = 0;
    bool del = false, print = false;
    Args exec;
};

bool findTests(const Find& f, const std::string& path, const fs::Entry& e) {
    for (const FindTest& t : f.tests) {
        bool r = false;
        switch (t.kind) {
            case FindTest::Name: r = glob(t.s.c_str(), e.name.c_str(), false); break;
            case FindTest::IName: r = glob(t.s.c_str(), e.name.c_str(), true); break;
            case FindTest::Path: r = glob(t.s.c_str(), path.c_str(), false); break;
            case FindTest::Type: r = (t.s == "d") == e.dir; break;
            case FindTest::Size: {
                const long long sz = (long long)e.size;
                r = e.dir ? false : t.cmp > 0 ? sz > t.n : t.cmp < 0 ? sz < t.n : sz == t.n;
                break;
            }
            case FindTest::Empty: {
                if (e.dir) {
                    std::vector<fs::Entry> l;
                    r = fs::list(path, l) && l.empty();
                } else {
                    r = e.size == 0;
                }
                break;
            }
        }
        if (r == t.neg)
            return false;
    }
    return true;
}

void findWalk(Shell& sh, const Find& f, const std::string& path, const std::string& shown, const fs::Entry& e, int depth) {
    if (sh.interrupted && sh.interrupted())
        return;
    const bool match = depth >= f.minDepth && findTests(f, path, e);
    if (match && !f.del) {
        if (!f.exec.empty()) {
            std::string line;
            for (const std::string& x : f.exec) {
                std::string arg = x;
                for (size_t p; (p = arg.find("{}")) != std::string::npos;)
                    arg.replace(p, 2, shown);
                line += (line.empty() ? "" : " ") + quote(arg);
            }
            sh.runLine(line);
        }
        if (f.print || f.exec.empty())
            sh.o().print(shown + "\n");
    }
    if (e.dir && depth < f.maxDepth) {
        std::vector<fs::Entry> list;
        if (path == "/") {
            for (const std::string& r : fs::roots()) {
                fs::Entry st;
                if (fs::mounted(r.c_str()) && fs::stat(r, st))
                    list.push_back({r.substr(1), st.dir, st.size});
            }
        } else {
            fs::list(path, list);
        }
        for (const fs::Entry& c : list) {
            const std::string cs = shown == "/" ? "/" + c.name : shown + "/" + c.name;
            findWalk(sh, f, fs::join(path, c.name), cs, c, depth + 1);
        }
    }
    if (match && f.del && depth > 0) {
        if (!(e.dir ? fs::remove(path) : fs::remove(path)))
            sh.fail("find: can't delete %s\n", shown.c_str());
    }
}

void cmdFind(Shell& sh, const Args& a) {
    Find f;
    Args paths;
    size_t i = 1;
    for (; i < a.size() && a[i][0] != '-' && a[i] != "!"; i++)
        paths.push_back(a[i]);
    bool neg = false;
    for (; i < a.size(); i++) {
        const std::string& x = a[i];
        auto arg = [&]() -> std::string {
            if (i + 1 >= a.size()) {
                sh.fail("find: %s needs an argument\n", x.c_str());
                return "";
            }
            return a[++i];
        };
        if (x == "!" || x == "-not") {
            neg = true;
            continue;
        }
        if (x == "-name" || x == "-iname" || x == "-path") {
            f.tests.push_back({x == "-name" ? FindTest::Name : x == "-iname" ? FindTest::IName : FindTest::Path, neg, arg(), 0, 0});
        } else if (x == "-type") {
            f.tests.push_back({FindTest::Type, neg, arg(), 0, 0});
        } else if (x == "-size") {
            std::string v = arg();
            FindTest t{FindTest::Size, neg, "", 0, 0};
            if (!v.empty() && (v[0] == '+' || v[0] == '-')) {
                t.cmp = v[0] == '+' ? 1 : -1;
                v.erase(0, 1);
            }
            long long n = atoll(v.c_str());
            const char u = v.empty() ? 'c' : v.back();
            if (u == 'k' || u == 'K')
                n *= 1024;
            else if (u == 'M')
                n *= 1024 * 1024;
            else if (u == 'G')
                n *= 1024LL * 1024 * 1024;
            t.n = n;
            f.tests.push_back(t);
        } else if (x == "-empty") {
            f.tests.push_back({FindTest::Empty, neg, "", 0, 0});
        } else if (x == "-maxdepth") {
            f.maxDepth = atoi(arg().c_str());
        } else if (x == "-mindepth") {
            f.minDepth = atoi(arg().c_str());
        } else if (x == "-print") {
            f.print = true;
        } else if (x == "-delete") {
            f.del = true;
        } else if (x == "-exec") {
            for (i++; i < a.size() && a[i] != ";" && a[i] != "+"; i++)
                f.exec.push_back(a[i]);
        } else {
            return (void)sh.fail("find: unknown option %s\n", x.c_str());
        }
        neg = false;
    }
    if (sh.status)
        return;
    if (paths.empty())
        paths.push_back(".");
    for (const std::string& p : paths) {
        const std::string path = sh.resolve(p);
        fs::Entry e;
        if (path == "/") {
            e = {"/", true, 0};
        } else if (!fs::stat(path, e)) {
            sh.fail("find: %s: no such file or directory\n", p.c_str());
            continue;
        }
        findWalk(sh, f, path, p, e, 0);
    }
}

// ---------------------------------------------------------------- дрібне

void cmdSeq(Shell& sh, const Args& a) {
    if (a.size() < 2 || a.size() > 4)
        return (void)usage(sh, a);
    double first = 1, inc = 1, last = atof(a.back().c_str());
    if (a.size() >= 3)
        first = atof(a[1].c_str());
    if (a.size() == 4)
        inc = atof(a[2].c_str());
    if (inc == 0)
        return (void)sh.fail("seq: zero increment\n");
    for (double v = first; inc > 0 ? v <= last + 1e-9 : v >= last - 1e-9; v += inc) {
        sh.o().printf("%g\n", v);
        if (sh.interrupted && sh.interrupted())
            break;
    }
}

void cmdBasename(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    std::string b = fs::basename(a[1].size() > 1 && a[1].back() == '/' ? a[1].substr(0, a[1].size() - 1) : a[1]);
    if (a.size() > 2 && b.size() > a[2].size() && b.compare(b.size() - a[2].size(), a[2].size(), a[2]) == 0)
        b.erase(b.size() - a[2].size());
    sh.o().print(b + "\n");
}

void cmdDirname(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    const std::string& p = a[1];
    const size_t s = p.rfind('/');
    sh.o().print((s == std::string::npos ? "." : s == 0 ? "/" : p.substr(0, s)) + "\n");
}

void cmdTrue(Shell&, const Args&) {
}

void cmdFalse(Shell& sh, const Args&) {
    sh.status = 1;
}

bool isNum(const std::string& s) {
    if (s.empty())
        return false;
    size_t i = s[0] == '-' || s[0] == '+' ? 1 : 0;
    if (i >= s.size())
        return false;
    for (; i < s.size(); i++)
        if (!isdigit(uint8_t(s[i])))
            return false;
    return true;
}

// test EXPR / [ EXPR ]: -e -f -d -s FILE, -z -n STR, = != , -eq -ne -lt -le -gt -ge, !
void cmdTest(Shell& sh, const Args& a0) {
    Args a(a0.begin() + 1, a0.end());
    if (a0[0] == "[") {
        if (a.empty() || a.back() != "]")
            return (void)sh.fail("[: missing ]\n");
        a.pop_back();
    }
    bool neg = false;
    if (!a.empty() && a[0] == "!") {
        neg = true;
        a.erase(a.begin());
    }
    bool r = false;
    if (a.empty()) {
        r = false;
    } else if (a.size() == 1) {
        r = !a[0].empty();
    } else if (a.size() == 2) {
        const std::string& op = a[0];
        fs::Entry e;
        const bool ex = fs::stat(sh.resolve(a[1]), e) || sh.resolve(a[1]) == "/";
        if (op == "-e")
            r = ex;
        else if (op == "-f")
            r = ex && !e.dir;
        else if (op == "-d")
            r = isDir(sh.resolve(a[1]));
        else if (op == "-s")
            r = ex && !e.dir && e.size > 0;
        else if (op == "-z")
            r = a[1].empty();
        else if (op == "-n")
            r = !a[1].empty();
        else
            return (void)sh.fail("test: unknown operator %s\n", op.c_str());
    } else if (a.size() == 3) {
        const std::string &x = a[0], &op = a[1], &y = a[2];
        if (op == "=" || op == "==")
            r = x == y;
        else if (op == "!=")
            r = x != y;
        else if (op[0] == '-' && isNum(x) && isNum(y)) {
            const long long p = atoll(x.c_str()), q = atoll(y.c_str());
            if (op == "-eq") r = p == q;
            else if (op == "-ne") r = p != q;
            else if (op == "-lt") r = p < q;
            else if (op == "-le") r = p <= q;
            else if (op == "-gt") r = p > q;
            else if (op == "-ge") r = p >= q;
            else return (void)sh.fail("test: unknown operator %s\n", op.c_str());
        } else {
            return (void)sh.fail("test: bad expression\n");
        }
    } else {
        return (void)sh.fail("test: too many arguments\n");
    }
    sh.status = (r != neg) ? 0 : 1;
}

// read [-p PROMPT] VAR... — рядок з термінала (або перший рядок stdin)
void cmdRead(Shell& sh, const Args& a) {
    size_t i = 1;
    std::string prompt;
    if (i + 1 < a.size() && a[i] == "-p") {
        prompt = a[i + 1];
        i += 2;
    }
    std::string line;
    bool ok;
    if (sh.in) {
        ok = sh.readInputLine(line); // while read x; do ...; done < файл — рядок за рядком
    } else {
        sh.term().print(prompt);
        ok = sh.readLine(line);
    }
    if (!line.empty() && line.back() == '\r')
        line.pop_back();
    Args vars(a.begin() + long(i), a.end());
    if (vars.empty())
        vars.push_back("REPLY");
    size_t p = 0;
    for (size_t k = 0; k < vars.size(); k++) {
        while (p < line.size() && isspace(uint8_t(line[p])))
            p++;
        size_t e = p;
        if (k + 1 == vars.size())
            e = line.size();
        else
            while (e < line.size() && !isspace(uint8_t(line[e])))
                e++;
        sh.env[vars[k]] = line.substr(p, e - p);
        p = e;
    }
    if (!ok)
        sh.status = 1;
}

} // namespace

extern const Command TEXT_COMMANDS[] = {
    {"cat", "cat [FILE...]  (no file - stdin)", cmdCat},
    {"head", "head [-n N | -N | -c BYTES] [FILE...]", cmdHead},
    {"tail", "tail [-n N | -N | -c BYTES] [-f] [FILE]  (-f - follow, ^C stops)", cmdTail},
    {"wc", "wc [-lwc] [FILE...]", cmdWc},
    {"grep", "grep [-ivncloqFr] PATTERN [FILE...]  (regex: . * + ? [] ^ $ | \\d \\w \\s)", cmdGrep},
    {"sort", "sort [-rnuf] [-k N] [-t SEP] [FILE...]", cmdSort},
    {"uniq", "uniq [-cdui] [FILE]", cmdUniq},
    {"cut", "cut -f LIST [-d SEP] [-s] | -c LIST [FILE...]  (LIST: 1,3-5,7-)", cmdCut},
    {"tr", "tr [-d] SET1 [SET2]  (a-z, \\n \\t)", cmdTr},
    {"tee", "tee [-a] [FILE...]", cmdTee},
    {"xargs", "xargs [-n N] [COMMAND [ARG...]]", cmdXargs},
    {"find", "find [PATH...] [-name|-iname|-path GLOB] [-type f|d] [-size [+-]N[kM]] [-empty] [!] [-maxdepth N] [-mindepth N] [-exec CMD {} ;] [-delete] [-print]", cmdFind},
    {"seq", "seq [FIRST [STEP]] LAST", cmdSeq},
    {"basename", "basename PATH [SUFFIX]", cmdBasename},
    {"dirname", "dirname PATH", cmdDirname},
    {"true", "true", cmdTrue},
    {"false", "false", cmdFalse},
    {"test", "test EXPR  (-e -f -d -s FILE, -z -n STR, = !=, -eq -ne -lt -le -gt -ge, !)", cmdTest},
    {"[", "[ EXPR ]", cmdTest},
    {"read", "read [-p PROMPT] [VAR...]", cmdRead},
};
extern const size_t TEXT_COMMANDS_COUNT = sizeof(TEXT_COMMANDS) / sizeof(TEXT_COMMANDS[0]);

} // namespace shell
