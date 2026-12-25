// Регулярні вирази: компіляція в програму з відносними переходами, виконання — усі варіанти разом (Pike VM).
#include "regex.h"

#include <ctype.h>
#include <string.h>

namespace shell {

namespace {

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

bool wordAt(const std::string& t, size_t i) {
    return i < t.size() && (isalnum(uint8_t(t[i])) || t[i] == '_' || uint8_t(t[i]) >= 0x80);
}

} // namespace

struct Regex::Compiler {
    const std::string& re;
    size_t i = 0;
    int groups = 0;
    bool parens = true;
    static constexpr size_t MAX = 1000; // інструкцій: {N,M} усередині {N,M} інакше розростається без межі

    static void add(Code& a, const Code& b) {
        if (a.size() + b.size() <= MAX)
            a.insert(a.end(), b.begin(), b.end());
    }

    // {N}, {N,}, {N,M} від i; false — звичайна дужка
    bool interval(int& lo, int& hi) {
        size_t k = i + 1;
        auto num = [&](int& v) {
            const size_t b = k;
            v = 0;
            while (k < re.size() && isdigit(uint8_t(re[k])) && k - b < 4)
                v = v * 10 + (re[k++] - '0');
            return k > b;
        };
        if (!num(lo))
            return false;
        hi = lo;
        if (k < re.size() && re[k] == ',') {
            k++;
            if (!num(hi))
                hi = -1;
        }
        if (k >= re.size() || re[k] != '}' || (hi >= 0 && hi < lo))
            return false;
        i = k + 1;
        return true;
    }

    static Code opt(const Code& f) {
        const int n = int(f.size());
        Code r{{Split, 1, n + 1}};
        add(r, f);
        return r;
    }
    static Code star(const Code& f) {
        const int n = int(f.size());
        Code r{{Split, 1, n + 2}};
        add(r, f);
        r.push_back({Jmp, -(n + 1), 0});
        return r;
    }

    Code atom(bool start) {
        const char c = re[i];
        if (parens && c == '(') {
            const int g = ++groups;
            i++;
            Code r;
            r.push_back({Save, g * 2, 0});
            add(r, alt());
            r.push_back({Save, g * 2 + 1, 0});
            i++; // )
            return r;
        }
        if (c == '^' && start)
            return i++, Code{{Bol, 0, 0}};
        if (c == '$' && (i + 1 == re.size() || re[i + 1] == '|' || (parens && re[i + 1] == ')')))
            return i++, Code{{Eol, 0, 0}};
        if (c == '\\' && i + 1 < re.size() && strchr("b<>", re[i + 1])) {
            i += 2;
            return Code{{re[i - 1] == 'b' ? WordB : re[i - 1] == '<' ? WordStart : WordEnd, 0, 0}};
        }
        const size_t len = atomLen(re.c_str() + i);
        const Code r{{Atom, int(i), int(len)}};
        i += len;
        return r;
    }

    Code cat() {
        Code r;
        bool start = true;
        while (i < re.size() && re[i] != '|' && !(parens && re[i] == ')')) {
            Code f = atom(start);
            start = false;
            while (i < re.size() && f[0].op != Bol) {
                int lo, hi;
                if (re[i] == '*') {
                    i++;
                    f = star(f);
                } else if (re[i] == '+') {
                    i++;
                    f.push_back({Split, -int(f.size()), 1});
                } else if (re[i] == '?') {
                    i++;
                    f = opt(f);
                } else if (re[i] == '{' && interval(lo, hi)) {
                    Code n;
                    for (int k = 0; k < lo; k++)
                        add(n, f);
                    if (hi < 0)
                        add(n, star(f));
                    for (int k = lo; k < hi; k++)
                        add(n, opt(f));
                    f = n;
                    if (f.empty())
                        break;
                } else {
                    break;
                }
            }
            add(r, f);
        }
        return r;
    }

    Code alt() {
        Code f = cat();
        while (i < re.size() && re[i] == '|') {
            i++;
            const Code g = cat();
            Code r{{Split, 1, int(f.size()) + 2}};
            add(r, f);
            r.push_back({Jmp, int(g.size()) + 1, 0});
            add(r, g);
            f = r;
        }
        return f;
    }

    // Дужки без пари — усі звичайні символи
    bool balanced() const {
        int d = 0;
        for (size_t k = 0; k < re.size(); k += atomLen(re.c_str() + k)) {
            if (re[k] == '(')
                d++;
            else if (re[k] == ')' && --d < 0)
                return false;
        }
        return d == 0;
    }
};

Regex::Regex(const std::string& r, bool ic) : re(r), ic(ic) {
    Compiler c{re};
    c.parens = c.balanced();
    code = c.alt();
    code.push_back({Match, 0, 0});
    // Межа MAX могла обрізати шматок — переходи за край ведуть у Match
    for (size_t k = 0; k < code.size(); k++) {
        Inst& in = code[k];
        auto clamp = [&](int d) {
            const int to = int(k) + d;
            return to < 0 || to >= int(code.size()) ? int(code.size()) - 1 - int(k) : d;
        };
        if (in.op == Split || in.op == Jmp)
            in.x = clamp(in.x);
        if (in.op == Split)
            in.y = clamp(in.y);
    }
    ncap = 2 * (c.groups > 9 ? 10 : c.groups + 1);
    size_t k = 0;
    while (code[k].op == Save)
        k++;
    if (code[k].op == Atom && code[k].y == 1 && re[size_t(code[k].x)] != '.' && !ic)
        first = uint8_t(re[size_t(code[k].x)]);
}

bool Regex::find(const std::string& t, size_t from, std::vector<int>& cap) const {
    if (code.empty() || from > t.size())
        return false;
    const size_t n = code.size(), nc = size_t(ncap);
    struct List {
        std::vector<int> pcs;
        std::vector<int> caps; // caps[pc * nc]
    };
    List a, b;
    a.caps.resize(n * nc);
    b.caps.resize(n * nc);
    std::vector<size_t> mark(n, 0); // позиція + 1, на якій pc уже додано
    struct Job {
        int pc, slot, old; // pc < 0 — повернути cur[slot]
    };
    std::vector<Job> stack;
    std::vector<int> cur(nc);
    auto addThread = [&](List& l, int pc0, size_t pos) {
        stack.push_back({pc0, 0, 0});
        while (!stack.empty()) {
            const Job j = stack.back();
            stack.pop_back();
            if (j.pc < 0) {
                cur[size_t(j.slot)] = j.old;
                continue;
            }
            const size_t pc = size_t(j.pc);
            if (mark[pc] == pos + 1)
                continue;
            mark[pc] = pos + 1;
            const Inst& in = code[pc];
            bool go = false;
            switch (in.op) {
                case Jmp: stack.push_back({j.pc + in.x, 0, 0}); break;
                case Split:
                    stack.push_back({j.pc + in.y, 0, 0});
                    stack.push_back({j.pc + in.x, 0, 0});
                    break;
                case Save:
                    if (size_t(in.x) < nc) {
                        stack.push_back({-1, in.x, cur[size_t(in.x)]});
                        cur[size_t(in.x)] = int(pos);
                    }
                    go = true;
                    break;
                case Bol: go = pos == 0; break;
                case Eol: go = pos == t.size(); break;
                case WordB:
                case WordStart:
                case WordEnd: {
                    const bool p = pos > 0 && wordAt(t, pos - 1), q = wordAt(t, pos);
                    go = in.op == WordB ? p != q : in.op == WordStart ? !p && q : p && !q;
                    break;
                }
                case Atom:
                case Match:
                    l.pcs.push_back(j.pc);
                    memcpy(&l.caps[pc * nc], cur.data(), nc * sizeof(int));
                    break;
            }
            if (go)
                stack.push_back({j.pc + 1, 0, 0});
        }
    };
    bool found = false;
    for (size_t pos = from;; pos++) {
        if (!found) {
            if (a.pcs.empty() && first >= 0) { // до найближчого можливого початку
                pos = t.find(char(first), pos);
                if (pos == std::string::npos)
                    return false;
            }
            if (a.pcs.empty() && code[0].op == Bol && pos > 0)
                return false;
            cur.assign(nc, -1);
            cur[0] = int(pos);
            addThread(a, 0, pos); // нові початки — після давніших
        }
        if (a.pcs.empty() && found)
            break;
        b.pcs.clear();
        const uint8_t c = pos < t.size() ? uint8_t(t[pos]) : 0;
        for (const int pc : a.pcs) {
            const Inst& in = code[size_t(pc)];
            const int* caps = &a.caps[size_t(pc) * nc];
            if (found && caps[0] > cap[0])
                continue; // початок правіше за знайдений
            if (in.op == Match) { // найлівіший і найдовший, як у POSIX
                if (!found || int(pos) > cap[1]) {
                    cap.assign(caps, caps + nc);
                    cap[1] = int(pos);
                    found = true;
                }
                continue;
            }
            if (pos < t.size() && atomMatch(re.c_str() + in.x, size_t(in.y), c, ic)) {
                cur.assign(caps, caps + nc);
                addThread(b, pc + 1, pos + 1);
            }
        }
        std::swap(a, b);
        if (pos >= t.size())
            break;
    }
    return found;
}

bool Regex::find(const std::string& t, size_t from, size_t& s, size_t& e) const {
    std::vector<int> cap;
    if (!find(t, from, cap))
        return false;
    s = size_t(cap[0]);
    e = size_t(cap[1]);
    return true;
}

bool Regex::match(const std::string& t) const {
    std::vector<int> cap;
    return find(t, 0, cap);
}

std::string Regex::fromBasic(const std::string& re, bool loose) {
    std::string r;
    for (size_t i = 0; i < re.size();) {
        const size_t len = atomLen(re.c_str() + i);
        const char c = re[i];
        if (c == '\\' && len == 2 && strchr("(){}+?|", re[i + 1])) {
            r += re[i + 1];
        } else if (len == 1 && strchr(loose ? "(){}" : "(){}+?|", c)) {
            r += '\\';
            r += c;
        } else if (c == '*' && (r.empty() || (r.size() > 1 && r.back() == '(' && r[r.size() - 2] != '\\') || r == "(")) {
            r += "\\*"; // * на початку — звичайна
        } else {
            r.append(re, i, len);
        }
        i += len;
    }
    return r;
}

} // namespace shell
