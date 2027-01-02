// Мова оболонки: лексер (сегменти між ; && || & ;; і переносами, here-doc), парсер у дерево (if/while/until/for/
// case/функції/{ }), виконання, розгортання ($(...), `...`, $((...)), параметри, ${...}) і маски файлів.
// Проста команда (з конвеєром і перенаправленнями) — як і раніше, Shell::runPipeline/runSimple.
#include "shell.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include <nilka.h>

#include "jobs.h"
#include "system/procs.h"
#include "system/users.h"

namespace shell {

struct Node {
    enum Kind { Simple, If, While, Until, For, Case, Func, Group, Sub } kind = Simple;
    std::string text; // Simple: команда; Sub: текст у ( ); For: змінна; Case: слово; Func: ім'я
    std::string words; // For: слова після in (сирі)
    bool hasIn = false;
    std::string heredoc;
    bool hasHeredoc = false, heredocExpand = true;
    // If: умова, тіло, умова, тіло... [, else]; While/Until: умова, тіло; For/Group/Func: тіло; Case: тіло на кожен шаблон
    std::vector<std::vector<std::shared_ptr<Node>>> lists;
    bool hasElse = false;
    bool negate = false; // ! команда
    std::vector<std::string> patterns; // Case
    std::string head; // конвеєр перед складеною командою: cmd | while ...
    std::string tail; // після done/fi/esac/}: перенаправлення або | конвеєр
    char op = ';'; // ';' '&' 'A' (&&) 'O' (||) 'C' (;;)
};

namespace {

using NodeP = std::shared_ptr<Node>;
using List = std::vector<NodeP>;
namespace fs = nilka::fs;

class StringOut : public Output {
public:
    void write(const char* s, size_t n) override {
        appendOutput(data, s, n);
    }
    std::string data;
};

class FileOut : public Output {
public:
    explicit FileOut(FILE* f) : f(f) {
    }
    void write(const char* s, size_t n) override {
        fwrite(s, 1, n, f);
    }
    FILE* f;
};

class NullOut : public Output {
public:
    void write(const char*, size_t) override {
    }
};

bool blank(const std::string& s) {
    return s.find_first_not_of(" \t\r\n") == std::string::npos;
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return "";
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool nameChar(char c, bool first) {
    return c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (!first && c >= '0' && c <= '9');
}

// Екранувати підставлене для split: \ " ' ` (пробіли лишаються — поділ на слова, як у sh)
std::string escape(const std::string& s) {
    std::string r;
    r.reserve(s.size());
    for (char c : s) {
        if (c == '\\' || c == '"' || c == '\'' || c == '`')
            r += '\\';
        r += c;
    }
    return r;
}

// ---------------------------------------------------------------- лексер

struct Seg {
    std::string text;
    char op;
    std::string heredoc;
    bool hasHeredoc = false, hdExpand = true;
};

enum class Lex { Ok, Incomplete };

// Кінець ( ... ), що починається в i; npos — не закрита
size_t matchParen(const std::string& t, size_t i) {
    const size_t e = skipSubst("$" + t.substr(i), 0);
    return e == std::string::npos ? e : e + i - 1;
}

// Після cur починається нова команда (дужка тут — підоболонка, а не частина слова)
bool commandStart(const std::string& cur) {
    const std::string s = trim(cur);
    if (s.empty() || s.back() == '|')
        return true;
    const size_t k = s.find_last_of(" \t\n");
    const std::string w = k == std::string::npos ? s : s.substr(k + 1);
    for (const char* kw : {"if", "while", "until", "do", "then", "else", "elif", "!", "{"})
        if (w == kw)
            return k == std::string::npos; // саме слово команди, а не "echo if ("
    return false;
}

Lex lex(const std::string& t, std::vector<Seg>& out) {
    std::string cur;
    struct Hd {
        size_t seg;
        std::string delim;
        bool strip, expand;
    };
    std::vector<Hd> hds; // ще без тіла (тіло — з наступного рядка)
    auto push = [&](char op) {
        if (blank(cur)) {
            if (op == 'C' && !out.empty())
                out.back().op = 'C'; // ;; на окремому рядку
            cur.clear();
            return;
        }
        out.push_back({trim(cur), op});
        cur.clear();
    };
    const size_t n = t.size();
    for (size_t i = 0; i < n; i++) {
        const char c = t[i];
        if (c == '\\' && i + 1 < n) {
            if (t[i + 1] == '\n') { // продовження рядка
                i++;
                continue;
            }
            cur += c;
            cur += t[++i];
            continue;
        }
        if (c == '\'' || c == '"') {
            const size_t start = i;
            cur += c;
            for (i++; i < n && t[i] != c; i++) {
                if (c == '"' && t[i] == '\\' && i + 1 < n)
                    cur += t[i++];
                else if (c == '"' && (t[i] == '`' || (t[i] == '$' && i + 1 < n && t[i + 1] == '('))) {
                    const size_t e = skipSubst(t, i);
                    if (e == std::string::npos)
                        return Lex::Incomplete;
                    cur.append(t, i, e - i + 1);
                    i = e;
                    continue;
                }
                cur += t[i];
            }
            if (i >= n) {
                (void)start;
                return Lex::Incomplete;
            }
            cur += c;
            continue;
        }
        if (c == '`' || (c == '$' && i + 1 < n && t[i + 1] == '(')) {
            const size_t e = skipSubst(t, i);
            if (e == std::string::npos)
                return Lex::Incomplete;
            cur.append(t, i, e - i + 1);
            i = e;
            continue;
        }
        if (c == '(' && commandStart(cur)) { // ( ... ) — підоболонка: ; і | усередині — її власні
            const size_t e = matchParen(t, i);
            if (e == std::string::npos)
                return Lex::Incomplete;
            cur.append(t, i, e - i + 1);
            i = e;
            continue;
        }
        if (c == '#' && (cur.empty() || cur.back() == ' ' || cur.back() == '\t' || cur.back() == '\n')) {
            while (i + 1 < n && t[i + 1] != '\n')
                i++;
            continue;
        }
        if (c == '<' && i + 1 < n && t[i + 1] == '<' && !(i + 2 < n && t[i + 2] == '<')) {
            // here-doc: <<[-]WORD; WORD у лапках — без підстановок
            size_t j = i + 2;
            bool strip = false;
            if (j < n && t[j] == '-') {
                strip = true;
                j++;
            }
            while (j < n && (t[j] == ' ' || t[j] == '\t'))
                j++;
            std::string delim;
            bool quoted = false;
            while (j < n && !strchr(" \t\n;&|<>", t[j])) {
                if (t[j] == '\'' || t[j] == '"') {
                    quoted = true;
                    j++;
                    continue;
                }
                if (t[j] == '\\') {
                    quoted = true;
                    j++;
                    if (j >= n)
                        break;
                }
                delim += t[j++];
            }
            if (!delim.empty()) {
                hds.push_back({out.size(), delim, strip, !quoted});
                i = j - 1;
                continue;
            }
        }
        char op = 0;
        if (c == '\n') {
            op = '\n';
        } else if (c == ';') {
            op = (i + 1 < n && t[i + 1] == ';') ? 'C' : ';';
            if (op == 'C')
                i++;
        } else if (c == '&' && i + 1 < n && t[i + 1] == '&') {
            op = 'A';
            i++;
        } else if (c == '|' && i + 1 < n && t[i + 1] == '|') {
            op = 'O';
            i++;
        } else if (c == '&' && !(i > 0 && (t[i - 1] == '>' || t[i - 1] == '<')) && !(i + 1 < n && t[i + 1] == '>')) {
            op = '&';
        }
        if (!op) {
            cur += c;
            continue;
        }
        // | у кінці рядка — конвеєр продовжується на наступному (&& || — так само: порожній сегмент не додається)
        if (op == '\n' && !blank(cur) && trim(cur).back() == '|' && hds.empty()) {
            cur += ' ';
            continue;
        }
        push(op == '\n' ? ';' : op);
        if (op == '\n' && !hds.empty()) {
            // тіла here-doc: рядки до роздільника
            size_t p = i + 1;
            for (Hd& h : hds) {
                std::string body;
                bool found = false;
                while (p <= n) {
                    size_t e = t.find('\n', p);
                    if (e == std::string::npos)
                        e = n;
                    std::string line = t.substr(p, e - p);
                    if (!line.empty() && line.back() == '\r')
                        line.pop_back();
                    p = e + 1;
                    std::string cmp = line;
                    if (h.strip)
                        cmp.erase(0, cmp.find_first_not_of('\t') == std::string::npos ? cmp.size() : cmp.find_first_not_of('\t'));
                    if (cmp == h.delim) {
                        found = true;
                        break;
                    }
                    body += (h.strip ? cmp : line) + "\n";
                    if (e >= n)
                        break;
                }
                if (!found)
                    return Lex::Incomplete;
                if (h.seg < out.size()) {
                    out[h.seg].heredoc = body;
                    out[h.seg].hasHeredoc = true;
                    out[h.seg].hdExpand = h.expand;
                }
            }
            hds.clear();
            i = p - 1;
        }
    }
    if (!hds.empty())
        return Lex::Incomplete; // here-doc без тіла
    if (!blank(cur)) {
        if (trim(cur).back() == '|')
            return Lex::Incomplete;
        push(';');
    } else if (!out.empty() && (out.back().op == 'A' || out.back().op == 'O')) {
        return Lex::Incomplete;
    }
    return Lex::Ok;
}

// ---------------------------------------------------------------- парсер

// Перше слово (до пробілу, ; | < >) і де починається решта
std::string firstWord(const std::string& t, size_t* restAt = nullptr) {
    size_t i = 0;
    while (i < t.size() && (t[i] == ' ' || t[i] == '\t'))
        i++;
    size_t j = i;
    while (j < t.size() && !strchr(" \t|<>;", t[j]))
        j++;
    if (restAt)
        *restAt = j;
    return t.substr(i, j - i);
}

struct Parser {
    std::vector<Seg>& s;
    size_t pos = 0;
    std::string err;
    bool incomplete = false;

    explicit Parser(std::vector<Seg>& s) : s(s) {
    }

    bool failed() const {
        return incomplete || !err.empty();
    }

    bool at(std::initializer_list<const char*> kws) {
        if (pos >= s.size())
            return false;
        const std::string w = firstWord(s[pos].text);
        for (const char* k : kws)
            if (w == k)
                return true;
        return false;
    }

    // Зʼїсти ключове слово; решта сегмента — наступна команда (той самий op)
    void eat() {
        size_t r;
        firstWord(s[pos].text, &r);
        const std::string rest = trim(s[pos].text.substr(r));
        if (rest.empty())
            pos++;
        else
            s[pos].text = rest;
    }

    bool expect(const char* kw) {
        if (failed())
            return false;
        if (pos >= s.size()) {
            incomplete = true;
            return false;
        }
        if (!at({kw})) {
            err = std::string("expected '") + kw + "' near '" + firstWord(s[pos].text) + "'";
            return false;
        }
        return true;
    }

    // Закривальне слово (fi/done/esac/}): решта — перенаправлення або конвеєр
    bool close(Node& n, const char* kw) {
        if (!expect(kw))
            return false;
        size_t r;
        firstWord(s[pos].text, &r);
        n.tail = trim(s[pos].text.substr(r));
        n.op = s[pos].op;
        pos++;
        return true;
    }

    List list(std::initializer_list<const char*> stops, bool caseItem = false) {
        List l;
        for (;;) {
            if (failed())
                return l;
            if (pos >= s.size()) {
                incomplete = true;
                return l;
            }
            if (at(stops))
                return l;
            NodeP n = command();
            if (!n)
                return l;
            l.push_back(n);
            if (caseItem && n->op == 'C')
                return l;
        }
    }

    NodeP command() {
        if (s[pos].text[0] == '(') {
            const std::string t = s[pos].text;
            const size_t e = matchParen(t, 0);
            if (e == std::string::npos || blank(t.substr(1, e - 1))) {
                err = "unexpected ')'";
                return nullptr;
            }
            auto sub = std::make_shared<Node>();
            sub->kind = Node::Sub;
            sub->text = t.substr(1, e - 1);
            sub->tail = trim(t.substr(e + 1));
            sub->op = s[pos].op;
            pos++;
            return sub;
        }
        const std::string w = firstWord(s[pos].text);
        if (w == "!") {
            const size_t at = pos;
            eat();
            if (pos != at) {
                err = "expected a command after '!'";
                return nullptr;
            }
            NodeP c = command();
            if (c)
                c->negate = !c->negate;
            return c;
        }
        static const char* const closers[] = {"then", "elif", "else", "fi", "do", "done", "esac", "}", nullptr};
        for (int i = 0; closers[i]; i++)
            if (w == closers[i]) {
                err = "unexpected '" + w + "'";
                return nullptr;
            }
        auto n = std::make_shared<Node>();
        if (w == "if") {
            n->kind = Node::If;
            eat();
            for (;;) {
                n->lists.push_back(list({"then"}));
                if (!expect("then"))
                    return nullptr;
                eat();
                n->lists.push_back(list({"elif", "else", "fi"}));
                if (failed())
                    return nullptr;
                if (at({"elif"})) {
                    eat();
                    continue;
                }
                if (at({"else"})) {
                    eat();
                    n->lists.push_back(list({"fi"}));
                    n->hasElse = true;
                }
                break;
            }
            return close(*n, "fi") ? n : nullptr;
        }
        if (w == "while" || w == "until") {
            n->kind = w == "while" ? Node::While : Node::Until;
            eat();
            n->lists.push_back(list({"do"}));
            if (!expect("do"))
                return nullptr;
            eat();
            n->lists.push_back(list({"done"}));
            return close(*n, "done") ? n : nullptr;
        }
        if (w == "for") {
            n->kind = Node::For;
            size_t r;
            firstWord(s[pos].text, &r);
            std::string rest = trim(s[pos].text.substr(r));
            size_t r2;
            n->text = firstWord(rest, &r2);
            rest = trim(rest.substr(r2));
            size_t r3;
            if (firstWord(rest, &r3) == "in") {
                n->hasIn = true;
                n->words = trim(rest.substr(r3));
                rest.clear();
            }
            if (n->text.empty() || !nameChar(n->text[0], true)) {
                err = "bad for variable";
                return nullptr;
            }
            if (rest.empty())
                pos++;
            else
                s[pos].text = rest; // for x do ...
            if (!expect("do"))
                return nullptr;
            eat();
            n->lists.push_back(list({"done"}));
            return close(*n, "done") ? n : nullptr;
        }
        if (w == "case") {
            n->kind = Node::Case;
            size_t r;
            firstWord(s[pos].text, &r);
            std::string rest = trim(s[pos].text.substr(r));
            const size_t r2 = wordEnd(rest, 0); // слово може мати пробіли: "$a b", $(cmd x)
            n->text = rest.substr(0, r2);
            rest = trim(rest.substr(r2));
            size_t r3;
            if (firstWord(rest, &r3) != "in") {
                err = "expected 'in' after case";
                return nullptr;
            }
            rest = trim(rest.substr(r3));
            if (rest.empty())
                pos++;
            else
                s[pos].text = rest;
            for (;;) {
                if (pos >= s.size()) {
                    incomplete = true;
                    return nullptr;
                }
                if (at({"esac"}))
                    break;
                // шаблон до ')' поза лапками
                std::string t = s[pos].text;
                size_t i = 0;
                if (t[0] == '(')
                    i = 1;
                char q = 0;
                size_t e = std::string::npos;
                for (size_t k = i; k < t.size(); k++) {
                    if (q) {
                        if (t[k] == q)
                            q = 0;
                    } else if (t[k] == '\\') {
                        k++;
                    } else if (t[k] == '\'' || t[k] == '"') {
                        q = t[k];
                    } else if (t[k] == ')') {
                        e = k;
                        break;
                    }
                }
                if (e == std::string::npos) {
                    err = "expected ')' in case";
                    return nullptr;
                }
                n->patterns.push_back(trim(t.substr(i, e - i)));
                const std::string body = trim(t.substr(e + 1));
                const char op = s[pos].op;
                if (body.empty()) {
                    pos++;
                    if (op == 'C') {
                        n->lists.push_back({});
                        continue;
                    }
                } else {
                    s[pos].text = body;
                }
                n->lists.push_back(list({"esac"}, true));
                if (failed())
                    return nullptr;
            }
            return close(*n, "esac") ? n : nullptr;
        }
        if (w == "{") {
            n->kind = Node::Group;
            eat();
            n->lists.push_back(list({"}"}));
            return close(*n, "}") ? n : nullptr;
        }
        // Функція: name() { ... }, name () { ... }, function name { ... }
        {
            std::string t = s[pos].text;
            std::string name;
            size_t after = std::string::npos;
            size_t r;
            const std::string fw = firstWord(t, &r);
            if (fw == "function") {
                size_t r2;
                const std::string rest = t.substr(r);
                name = firstWord(rest, &r2);
                after = r + r2;
                if (name.size() > 2 && name.compare(name.size() - 2, 2, "()") == 0)
                    name.erase(name.size() - 2);
                const std::string tl = trim(t.substr(after));
                if (tl.compare(0, 2, "()") == 0)
                    after = t.find("()", after) + 2;
            } else if (fw.size() > 2 && fw.compare(fw.size() - 2, 2, "()") == 0) {
                name = fw.substr(0, fw.size() - 2);
                after = r;
            } else if (!fw.empty()) {
                const std::string tl = trim(t.substr(r));
                if (tl.compare(0, 2, "()") == 0) {
                    name = fw;
                    after = t.find("()", r) + 2;
                }
            }
            bool okName = !name.empty();
            for (size_t k = 0; k < name.size(); k++)
                okName = okName && (nameChar(name[k], k == 0) || name[k] == '-' || name[k] == '.');
            if (okName && after != std::string::npos) {
                n->kind = Node::Func;
                n->text = name;
                const std::string rest = trim(t.substr(after));
                if (rest.empty())
                    pos++;
                else
                    s[pos].text = rest;
                if (!expect("{"))
                    return nullptr;
                eat();
                n->lists.push_back(list({"}"}));
                return close(*n, "}") ? n : nullptr;
            }
        }
        // Проста команда; cmd | while/for/if/{ ... — конвеєр у складену
        const std::vector<std::string> st = splitPipeline(s[pos].text);
        if (st.size() > 1) {
            const std::string lw = firstWord(st.back());
            if (lw == "while" || lw == "until" || lw == "for" || lw == "if" || lw == "{" || lw == "case" || lw[0] == '(') {
                std::string head;
                for (size_t k = 0; k + 1 < st.size(); k++)
                    head += (k ? "|" : "") + st[k];
                s[pos].text = trim(st.back());
                NodeP c = command();
                if (c)
                    c->head = head;
                return c;
            }
        }
        n->text = s[pos].text;
        n->heredoc = s[pos].heredoc;
        n->hasHeredoc = s[pos].hasHeredoc;
        n->heredocExpand = s[pos].hdExpand;
        n->op = s[pos].op;
        pos++;
        return n;
    }

    List program() {
        List l;
        while (pos < s.size() && !failed()) {
            NodeP n = command();
            if (!n)
                break;
            l.push_back(n);
        }
        return l;
    }
};

// ---------------------------------------------------------------- маски файлів

bool fnmatch(const char* p, const char* s) {
    while (*p) {
        if (*p == '*') {
            while (*p == '*')
                p++;
            if (!*p)
                return true;
            for (; *s; s++)
                if (fnmatch(p, s))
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
        if (*p == '[') {
            const char* q = p + 1;
            bool neg = false;
            if (*q == '!' || *q == '^') {
                neg = true;
                q++;
            }
            bool m = false;
            const char* start = q;
            while (*q && (*q != ']' || q == start)) {
                if (q[1] == '-' && q[2] && q[2] != ']') {
                    if (uint8_t(*s) >= uint8_t(q[0]) && uint8_t(*s) <= uint8_t(q[2]))
                        m = true;
                    q += 3;
                } else {
                    if (*q == *s)
                        m = true;
                    q++;
                }
            }
            if (*q != ']') { // не клас — буквально '['
                if (*s != '[')
                    return false;
                p++;
                s++;
                continue;
            }
            if (m == neg)
                return false;
            p = q + 1;
            s++;
            continue;
        }
        if (*p == '\\' && p[1])
            p++;
        if (*p != *s)
            return false;
        p++;
        s++;
    }
    return !*s;
}

bool hasWild(const std::string& s) {
    return s.find_first_of("*?[") != std::string::npos;
}

std::vector<std::string> glob(Shell& sh, const std::string& pat) {
    std::vector<std::string> comps;
    size_t i = 0;
    while (i < pat.size()) {
        size_t j = pat.find('/', i);
        if (j == std::string::npos)
            j = pat.size();
        if (j > i)
            comps.push_back(pat.substr(i, j - i));
        i = j + 1;
    }
    std::vector<std::string> cur{pat[0] == '/' ? "/" : ""};
    for (const std::string& c : comps) {
        std::vector<std::string> next;
        for (const std::string& pre : cur) {
            const std::string join = pre.empty() || pre.back() == '/' ? pre : pre + "/";
            if (!hasWild(c)) {
                next.push_back(join + c);
                continue;
            }
            const std::string dir = sh.resolve(pre.empty() ? "." : pre);
            std::vector<std::string> names;
            if (dir == "/") {
                for (const std::string& r : fs::roots())
                    names.push_back(r.substr(1));
            } else {
                std::vector<fs::Entry> es;
                if (fs::list(dir, es))
                    for (const fs::Entry& e : es)
                        names.push_back(e.name);
            }
            for (const std::string& nm : names)
                if ((nm[0] != '.' || c[0] == '.') && fnmatch(c.c_str(), nm.c_str()))
                    next.push_back(join + nm);
        }
        cur.swap(next);
        if (cur.empty())
            break;
    }
    std::vector<std::string> r;
    fs::Entry e;
    for (const std::string& p : cur)
        if (fs::stat(sh.resolve(p), e))
            r.push_back(p);
    std::sort(r.begin(), r.end());
    return r;
}

// ---------------------------------------------------------------- арифметика $((...))

struct Arith {
    Shell& sh;
    const char* p;
    bool bad = false;

    void ws() {
        while (*p == ' ' || *p == '\t' || *p == '\n')
            p++;
    }
    bool take(const char* op) {
        ws();
        const size_t n = strlen(op);
        if (strncmp(p, op, n) == 0) {
            // не плутати < з <=, = з ==
            if (n == 1 && (op[0] == '<' || op[0] == '>' || op[0] == '!' || op[0] == '=') && p[1] == '=')
                return false;
            if (n == 1 && (op[0] == '&' || op[0] == '|' || op[0] == '<' || op[0] == '>') && p[1] == op[0])
                return false;
            if (n == 1 && op[0] == '*' && p[1] == '*')
                return false;
            p += n;
            return true;
        }
        return false;
    }
    std::string ident() {
        const char* s = p;
        while (nameChar(*p, false))
            p++;
        return std::string(s, size_t(p - s));
    }
    long long value(const std::string& name) {
        return strtoll(sh.getenv(name).c_str(), nullptr, 0);
    }
    long long primary() {
        ws();
        if (take("(")) {
            const long long v = expr();
            if (!take(")"))
                bad = true;
            return v;
        }
        if (take("!"))
            return !unary();
        if ((*p == '+' || *p == '-') && p[1] == *p) { // ++x --x
            const char* q = p + 2;
            while (*q == ' ' || *q == '\t')
                q++;
            if (nameChar(*q, true)) {
                const int d = *p == '+' ? 1 : -1;
                p = q;
                const std::string name = ident();
                const long long v = value(name) + d;
                sh.env[name] = std::to_string(v);
                return v;
            }
        }
        if (take("-"))
            return -unary();
        if (take("+"))
            return unary();
        if (take("~"))
            return ~unary();
        if (isdigit(uint8_t(*p))) {
            char* e;
            const long long v = strtoll(p, &e, 0);
            p = e;
            return v;
        }
        if (nameChar(*p, true)) {
            const std::string name = ident();
            ws();
            if ((*p == '+' || *p == '-') && p[1] == *p) { // x++ x--
                const long long v = value(name);
                sh.env[name] = std::to_string(*p == '+' ? v + 1 : v - 1);
                p += 2;
                return v;
            }
            if (*p == '=' && p[1] != '=') { // присвоєння i=i+1
                p++;
                const long long v = expr();
                sh.env[name] = std::to_string(v);
                return v;
            }
            if (*p && strchr("+-*/%", *p) && p[1] == '=' && p[2] != '=') { // i+=2
                const char op = *p;
                p += 2;
                const long long d = expr();
                long long v = value(name);
                if ((op == '/' || op == '%') && !d) {
                    bad = true;
                    return 0;
                }
                v = op == '+' ? v + d : op == '-' ? v - d : op == '*' ? v * d : op == '/' ? v / d : v % d;
                sh.env[name] = std::to_string(v);
                return v;
            }
            return value(name);
        }
        bad = true;
        return 0;
    }
    long long unary() {
        return primary();
    }
    long long power() {
        long long b = unary();
        ws();
        if (strncmp(p, "**", 2) == 0) {
            p += 2;
            const long long e = power();
            long long r = 1;
            for (long long i = 0; i < e && i < 64; i++)
                r *= b;
            return r;
        }
        return b;
    }
    long long mul() {
        long long v = power();
        for (;;) {
            if (take("*"))
                v *= power();
            else if (take("/")) {
                const long long d = power();
                if (!d) {
                    bad = true;
                    return 0;
                }
                v /= d;
            } else if (take("%")) {
                const long long d = power();
                if (!d) {
                    bad = true;
                    return 0;
                }
                v %= d;
            } else
                return v;
        }
    }
    long long add() {
        long long v = mul();
        for (;;) {
            if (take("+"))
                v += mul();
            else if (take("-"))
                v -= mul();
            else
                return v;
        }
    }
    long long shift() {
        long long v = add();
        for (;;) {
            if (take("<<"))
                v = (long long)((unsigned long long)v << (add() & 63));
            else if (take(">>"))
                v >>= add() & 63;
            else
                return v;
        }
    }
    long long cmp() {
        long long v = shift();
        for (;;) {
            if (take("<="))
                v = v <= shift();
            else if (take(">="))
                v = v >= shift();
            else if (take("<"))
                v = v < shift();
            else if (take(">"))
                v = v > shift();
            else
                return v;
        }
    }
    long long eq() {
        long long v = cmp();
        for (;;) {
            if (take("=="))
                v = v == cmp();
            else if (take("!="))
                v = v != cmp();
            else
                return v;
        }
    }
    long long band() {
        long long v = eq();
        while (take("&"))
            v &= eq();
        return v;
    }
    long long bor() {
        long long v = band();
        while (take("|"))
            v |= band();
        return v;
    }
    long long land() {
        long long v = bor();
        while (take("&&")) {
            const long long r = bor();
            v = v && r;
        }
        return v;
    }
    long long expr() {
        long long v = land();
        while (take("||")) {
            const long long r = land();
            v = v || r;
        }
        ws();
        if (*p == '?') {
            p++;
            const long long a = expr();
            if (!take(":"))
                bad = true;
            const long long b = expr();
            return v ? a : b;
        }
        return v;
    }
};

} // namespace

// Кінець підстановки, що починається в i: $(...), $((...)) або `...`; npos — не закрита
size_t skipSubst(const std::string& s, size_t i) {
    if (s[i] == '`') {
        for (size_t j = i + 1; j < s.size(); j++) {
            if (s[j] == '\\') {
                j++;
                continue;
            }
            if (s[j] == '`')
                return j;
        }
        return std::string::npos;
    }
    int depth = 0;
    char q = 0;
    for (size_t j = i + 1; j < s.size(); j++) {
        const char c = s[j];
        if (q) {
            if (c == q)
                q = 0;
            else if (c == '\\' && q == '"')
                j++;
            continue;
        }
        if (c == '\\') {
            j++;
            continue;
        }
        if (c == '\'' || c == '"') {
            q = c;
            continue;
        }
        if (c == '(')
            depth++;
        else if (c == ')' && --depth == 0)
            return j;
    }
    return std::string::npos;
}

// Розбити конвеєр за '|' (поза лапками й підстановками; || — не конвеєр)
std::vector<std::string> splitPipeline(const std::string& text) {
    std::vector<std::string> st;
    std::string cur;
    char quote = 0;
    for (size_t i = 0; i < text.size(); i++) {
        const char c = text[i];
        if (quote) {
            if (c == quote)
                quote = 0;
            else if (c == '\\' && quote == '"' && i + 1 < text.size()) {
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
        } else if (c == '`' || (c == '$' && i + 1 < text.size() && text[i + 1] == '(')) {
            const size_t e = skipSubst(text, i);
            const size_t end = e == std::string::npos ? text.size() - 1 : e;
            cur.append(text, i, end - i + 1);
            i = end;
            continue;
        } else if (c == '(' && blank(cur)) {
            const size_t e = matchParen(text, i);
            const size_t end = e == std::string::npos ? text.size() - 1 : e;
            cur.append(text, i, end - i + 1);
            i = end;
            continue;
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

std::vector<std::string> globArgs(Shell& sh, const Args& args, const std::vector<bool>& wild) {
    Args out;
    for (size_t i = 0; i < args.size(); i++) {
        if (i < wild.size() && wild[i]) {
            const std::vector<std::string> m = glob(sh, args[i]);
            if (!m.empty()) {
                out.insert(out.end(), m.begin(), m.end());
                continue;
            }
        }
        out.push_back(args[i]);
    }
    return out;
}

bool globMatch(const std::string& pattern, const std::string& s) {
    return fnmatch(pattern.c_str(), s.c_str());
}

// ---------------------------------------------------------------- виконання

struct Exec {
    static std::string capture(Shell& sh, const std::string& cmd) {
        StringOut so;
        Output* saved = sh.out;
        sh.out = &so;
        const bool savedPiped = sh.piped;
        sh.piped = true;
        sh.runSub(cmd);
        sh.out = saved;
        sh.piped = savedPiped;
        std::string r = so.data;
        while (!r.empty() && (r.back() == '\n' || r.back() == '\r'))
            r.pop_back();
        return r;
    }

    static std::string param(Shell& sh, const std::string& name) {
        if (name.size() == 1 && isdigit(uint8_t(name[0]))) {
            const size_t k = size_t(name[0] - '0');
            return k < sh.params.size() ? sh.params[k] : "";
        }
        if (name == "#")
            return std::to_string(sh.params.empty() ? 0 : sh.params.size() - 1);
        if (name == "?")
            return std::to_string(sh.status);
        if (name == "!")
            return sh.lastBg ? std::to_string(sh.lastBg) : std::string();
        if (name == "@" || name == "*") {
            std::string r;
            for (size_t k = 1; k < sh.params.size(); k++)
                r += (k > 1 ? " " : "") + sh.params[k];
            return r;
        }
        if (name == "$")
            return "1";
        return sh.getenv(name);
    }

    // set -u: незадана змінна — помилка (скрипт завершується)
    static void unbound(Shell& sh, const std::string& name) {
        if (!sh.nounset || name.empty() || sh.isSet(name))
            return;
        sh.fail("sh: %s: unbound variable\n", name.c_str());
        sh.badExpand = true;
        if (sh.depth > 0)
            sh.quit = true;
    }

    static std::string expand(Shell& sh, const std::string& line, bool raw, bool value = false) { // value — права частина присвоєння
        std::string r;
        char quote = 0;
        auto put = [&](const std::string& v) {
            r += raw ? v : escape(v);
        };
        for (size_t i = 0; i < line.size(); i++) {
            const char c = line[i];
            if (!raw && quote == '\'') {
                if (c == '\'')
                    quote = 0;
                r += c;
                continue;
            }
            if (c == '\\' && i + 1 < line.size()) {
                if (raw && line[i + 1] != '$' && line[i + 1] != '`' && line[i + 1] != '\\') {
                    r += c; // here-doc: \ лишається, крім \$ \` \\ .
                    continue;
                }
                if (!raw)
                    r += c;
                r += line[++i];
                continue;
            }
            if (!raw && c == '\'' && !quote) {
                quote = c;
                r += c;
                continue;
            }
            if (!raw && c == '"') {
                quote = quote ? 0 : c;
                r += c;
                continue;
            }
            // ~ і ~user на початку слова поза лапками -> домашня папка; після : — лише в присвоєнні (PATH=a:~/b, а не scp HOST:~/f)
            auto assigned = [&] {
                if (value)
                    return true;
                const size_t w = line.find_last_of(" \t;", i);
                const size_t from = w == std::string::npos ? 0 : w + 1;
                return line.substr(from, i - from).find('=') != std::string::npos;
            };
            if (c == '~' && !raw && !quote && (i == 0 || strchr(" \t=", line[i - 1]) || (line[i - 1] == ':' && assigned()))) {
                size_t e = i + 1;
                while (e < line.size() && !strchr(" \t/;|&<>:", line[e]))
                    e++;
                const std::string who = line.substr(i + 1, e - i - 1);
                std::string home;
                if (who.empty()) {
                    home = sh.getenv("HOME");
                } else {
                    users::User u;
                    if (users::find(who, u))
                        home = u.home;
                }
                if (!home.empty()) {
                    put(home);
                    i = e - 1;
                    continue;
                }
            }
            if (c == '`') {
                const size_t e = skipSubst(line, i);
                if (e == std::string::npos) {
                    r += c;
                    continue;
                }
                put(capture(sh, line.substr(i + 1, e - i - 1)));
                i = e;
                continue;
            }
            if (c != '$' || i + 1 >= line.size()) {
                r += c;
                continue;
            }
            const char d = line[i + 1];
            if (d == '(' && i + 2 < line.size() && line[i + 2] == '(') { // $((...))
                const size_t e = skipSubst(line, i);
                if (e != std::string::npos && e >= 1 && line[e - 1] == ')') {
                    const std::string inner = expand(sh, line.substr(i + 3, e - i - 4), true);
                    Arith a{sh, inner.c_str()};
                    const long long v = a.expr();
                    a.ws();
                    if (a.bad || *a.p)
                        sh.fail("sh: arithmetic error: %s\n", inner.c_str());
                    r += std::to_string(v);
                    i = e;
                    continue;
                }
            }
            if (d == '(') {
                const size_t e = skipSubst(line, i);
                if (e == std::string::npos) {
                    r += c;
                    continue;
                }
                put(capture(sh, line.substr(i + 2, e - i - 2)));
                i = e;
                continue;
            }
            if (d == '{') {
                const size_t e = line.find('}', i + 2);
                if (e == std::string::npos) {
                    r += c;
                    continue;
                }
                std::string body = line.substr(i + 2, e - i - 2);
                i = e;
                if (!body.empty() && body[0] == '#' && body.size() > 1) {
                    r += std::to_string(param(sh, body.substr(1)).size());
                    continue;
                }
                size_t k = 0;
                while (k < body.size() && (nameChar(body[k], k == 0) || (k == 0 && strchr("0123456789#?@*", body[k]))))
                    k++;
                const std::string name = body.substr(0, k);
                std::string v = param(sh, name);
                if (k == body.size())
                    unbound(sh, name);
                if (k < body.size()) {
                    const bool colon = body[k] == ':';
                    const size_t o = k + (colon ? 1 : 0);
                    const char op = o < body.size() ? body[o] : 0;
                    const std::string word = expand(sh, body.substr(o + 1), true);
                    const bool unset = colon ? v.empty() : (sh.env.find(name) == sh.env.end() && param(sh, name).empty());
                    if (op == '-' && unset)
                        v = word;
                    else if (op == '=' && unset) {
                        v = word;
                        sh.env[name] = word;
                    } else if (op == '+')
                        v = unset ? "" : word;
                    else if (op == '?' && unset) {
                        sh.fail("sh: %s: %s\n", name.c_str(), word.empty() ? "not set" : word.c_str());
                        v.clear();
                        sh.badExpand = true;
                        if (sh.depth > 0)
                            sh.quit = true;
                    }
                }
                put(v);
                continue;
            }
            if (d == '@' && quote == '"' && !raw) { // "$@" — кожен параметр окремим словом
                for (size_t k = 1; k < sh.params.size(); k++)
                    r += (k > 1 ? "\" \"" : "") + escape(sh.params[k]);
                i++;
                continue;
            }
            if (isdigit(uint8_t(d)) || strchr("#?@*$!", d)) {
                put(param(sh, std::string(1, d)));
                i++;
                continue;
            }
            if (nameChar(d, true)) {
                size_t e = i + 1;
                while (e < line.size() && nameChar(line[e], false))
                    e++;
                unbound(sh, line.substr(i + 1, e - i - 1));
                put(sh.getenv(line.substr(i + 1, e - i - 1)));
                i = e - 1;
                continue;
            }
            r += c;
        }
        return r;
    }

    static void runList(Shell& sh, const List& l) {
        char prev = ';';
        for (const NodeP& n : l) {
            const bool skip = (prev == 'A' && sh.status != 0) || (prev == 'O' && sh.status == 0);
            prev = n->op == 'C' ? ';' : n->op;
            if (skip)
                continue;
            if (n->op == '&' && n->kind == Node::Simple && n->head.empty()) {
                const int pid = jobs::start(n->text, sh.cwd, sh.env);
                if (pid) {
                    sh.termOut->printf("[%d]\n", pid);
                    sh.children.erase(std::remove_if(sh.children.begin(), sh.children.end(), [](int p) { return !procs::alive(p); }),
                                      sh.children.end());
                    sh.children.push_back(pid);
                    sh.lastBg = pid;
                    sh.status = 0;
                } else {
                    sh.fail("sh: fork: not enough memory\n");
                }
            } else {
                run(sh, n);
                if (n->negate && !sh.stopping())
                    sh.status = sh.status ? 0 : 1;
            }
            // set -e: невдала команда (не ліва частина && / ||, не умова) завершує скрипт
            if (sh.errexit && sh.status != 0 && sh.depth > 0 && sh.condDepth == 0 && n->op != 'A' && n->op != 'O' &&
                !n->negate && !sh.stopping())
                sh.quit = true;
            if (sh.stopping())
                break;
        }
    }

    // Перенаправлення після складеної команди: < > >> 2> 2>> 2>&1; | — конвеєр далі
    static void run(Shell& sh, const NodeP& np) {
        Node& n = *np;
        if (n.head.empty() && (n.tail.empty() || n.kind == Node::Simple))
            return body(sh, np);
        const std::string* savedIn = sh.in;
        Output* savedOut = sh.out;
        Output* savedErr = sh.errTo;
        const bool savedPiped = sh.piped;
        const std::string* savedCur = sh.cursorFor;
        const size_t savedPos = sh.cursorPos;
        std::string headData, inData;
        if (!n.head.empty()) {
            StringOut so;
            sh.out = &so;
            sh.piped = true;
            sh.runPipeline(n.head);
            sh.out = savedOut;
            sh.piped = savedPiped;
            headData = std::move(so.data);
            sh.in = &headData;
            sh.cursorFor = sh.in;
            sh.cursorPos = 0;
        }
        std::string tail = n.tail;
        std::string pipeRest;
        {
            const std::vector<std::string> st = splitPipeline(tail);
            if (st.size() > 1) {
                tail = st[0];
                for (size_t k = 1; k < st.size(); k++)
                    pipeRest += (k > 1 ? "|" : "") + st[k];
            }
        }
        FILE* outF = nullptr;
        FILE* errF = nullptr;
        NullOut nullOut;
        std::unique_ptr<FileOut> fo, fe;
        StringOut pipeOut;
        bool ok = true;
        const Args t = split(sh.expand(tail));
        for (size_t k = 0; k < t.size() && ok; k++) {
            std::string op = t[k], file;
            static const char* const ops[] = {"2>&1", "2>>", "2>", ">>", ">", "<"};
            const char* m = nullptr;
            for (const char* o : ops)
                if (op.compare(0, strlen(o), o) == 0) {
                    m = o;
                    break;
                }
            if (!m) {
                sh.fail("sh: unexpected '%s' after block\n", op.c_str());
                ok = false;
                break;
            }
            if (!strcmp(m, "2>&1")) {
                sh.errTo = sh.out;
                continue;
            }
            file = op.substr(strlen(m));
            if (file.empty() && k + 1 < t.size())
                file = t[++k];
            if (file.empty()) {
                sh.fail("sh: missing file after %s\n", m);
                ok = false;
                break;
            }
            if (!strcmp(m, "<")) {
                inData.clear();
                FILE* f = file == "/dev/null" ? nullptr : fs::open(sh.resolve(file), "rb");
                if (!f && file != "/dev/null") {
                    sh.fail("sh: %s: can't open\n", file.c_str());
                    ok = false;
                    break;
                }
                if (f) {
                    char b[512];
                    size_t r;
                    while ((r = fread(b, 1, sizeof b, f)) > 0)
                        inData.append(b, r);
                    fclose(f);
                }
                sh.in = &inData;
                sh.cursorFor = sh.in;
                sh.cursorPos = 0;
                continue;
            }
            const bool err = m[0] == '2';
            const bool app = strstr(m, ">>") != nullptr;
            if (file == "/dev/null") {
                (err ? sh.errTo : sh.out) = &nullOut;
                continue;
            }
            FILE*& slot = err ? errF : outF;
            slot = fs::open(sh.resolve(file), app ? "ab" : "wb");
            if (!slot) {
                sh.fail("sh: can't open %s\n", file.c_str());
                ok = false;
                break;
            }
            if (err) {
                fe.reset(new FileOut(slot));
                sh.errTo = fe.get();
            } else {
                fo.reset(new FileOut(slot));
                sh.out = fo.get();
            }
        }
        if (ok && !pipeRest.empty()) {
            sh.out = &pipeOut;
            sh.piped = true;
        } else if (ok) {
            sh.piped = sh.out != sh.termOut;
        }
        if (ok)
            body(sh, np);
        sh.out = savedOut;
        sh.errTo = savedErr;
        sh.piped = savedPiped;
        if (outF)
            fclose(outF);
        if (errF)
            fclose(errF);
        if (ok && !pipeRest.empty() && !sh.stopping()) {
            sh.in = &pipeOut.data;
            sh.runPipeline(pipeRest);
        }
        sh.in = savedIn;
        sh.cursorFor = savedCur;
        sh.cursorPos = savedPos;
    }

    static bool builtin(Shell& sh, Node& n) {
        const std::string w = firstWord(n.text);
        if (w != "break" && w != "continue" && w != "return" && w != "shift") // local — команда (cmd_shell.cpp)
            return false;
        const Args a = split(sh.expand(n.text));
        const int k = a.size() > 1 ? atoi(a[1].c_str()) : (w == "return" ? sh.status : 1);
        if (w == "break" || w == "continue") {
            if (!sh.loopDepth) {
                sh.fail("sh: %s: only meaningful in a loop\n", w.c_str());
                return true;
            }
            (w == "break" ? sh.breakN : sh.continueN) = std::max(1, std::min(k, sh.loopDepth));
            sh.status = 0;
        } else if (w == "return") {
            sh.returning = true;
            sh.status = k;
        } else if (w == "shift") {
            const size_t m = size_t(std::max(0, k));
            if (sh.params.size() > 1)
                sh.params.erase(sh.params.begin() + 1, sh.params.begin() + long(std::min(sh.params.size(), m + 1)));
            sh.status = 0;
        }
        return true;
    }

    static void body(Shell& sh, const NodeP& np) {
        Node& n = *np;
        switch (n.kind) {
        case Node::Simple: {
            if (builtin(sh, n))
                return;
            if (n.hasHeredoc) {
                const std::string doc = n.heredocExpand ? expand(sh, n.heredoc, true) : n.heredoc;
                const std::string* savedIn = sh.in;
                const std::string* savedCur = sh.cursorFor;
                const size_t savedPos = sh.cursorPos;
                sh.in = &doc;
                sh.cursorFor = sh.in;
                sh.cursorPos = 0;
                sh.runPipeline(n.text);
                sh.in = savedIn;
                sh.cursorFor = savedCur;
                sh.cursorPos = savedPos;
            } else {
                sh.runPipeline(n.text);
            }
            return;
        }
        case Node::If: {
            const size_t pairs = (n.lists.size() - (n.hasElse ? 1 : 0)) / 2;
            for (size_t k = 0; k < pairs; k++) {
                const size_t i = k * 2;
                sh.condDepth++;
                runList(sh, n.lists[i]);
                sh.condDepth--;
                if (sh.stopping())
                    return;
                if (sh.status == 0) {
                    runList(sh, n.lists[i + 1]);
                    return;
                }
            }
            if (n.hasElse)
                runList(sh, n.lists.back());
            else
                sh.status = 0;
            return;
        }
        case Node::While:
        case Node::Until: {
            sh.loopDepth++;
            int last = 0;
            for (;;) {
                sh.condDepth++;
                runList(sh, n.lists[0]);
                sh.condDepth--;
                if (sh.quit || sh.returning || sh.breakN || sh.continueN || (sh.interrupted && sh.interrupted()))
                    break;
                if ((sh.status == 0) != (n.kind == Node::While))
                    break;
                runList(sh, n.lists[1]);
                last = sh.status;
                if (loopControl(sh))
                    break;
            }
            sh.loopDepth--;
            sh.status = last;
            return;
        }
        case Node::For: {
            Args items;
            if (n.hasIn) {
                std::vector<bool> wild;
                const Args raw = split(sh.expand(n.words), &wild);
                items = globArgs(sh, raw, wild);
            } else {
                items.assign(sh.params.begin() + (sh.params.empty() ? 0 : 1), sh.params.end());
            }
            sh.loopDepth++;
            sh.status = 0;
            for (const std::string& it : items) {
                sh.env[n.text] = it;
                runList(sh, n.lists[0]);
                if (loopControl(sh))
                    break;
            }
            sh.loopDepth--;
            return;
        }
        case Node::Case: {
            const Args w = split(sh.expand(n.text), nullptr, nullptr, true);
            const std::string word = w.empty() ? "" : w[0];
            sh.status = 0;
            for (size_t i = 0; i < n.patterns.size(); i++) {
                // шаблони через | поза лапками
                const std::vector<std::string> alts = splitPipeline(n.patterns[i]);
                bool hit = false;
                for (const std::string& alt : alts) {
                    const Args p = split(sh.expand(trim(alt)));
                    std::string pat;
                    for (size_t k = 0; k < p.size(); k++)
                        pat += (k ? " " : "") + p[k];
                    if (fnmatch(pat.c_str(), word.c_str())) {
                        hit = true;
                        break;
                    }
                }
                if (hit) {
                    runList(sh, n.lists[i]);
                    return;
                }
            }
            return;
        }
        case Node::Sub:
            sh.runSub(n.text);
            return;
        case Node::Group:
            runList(sh, n.lists[0]);
            return;
        case Node::Func:
            sh.functions[n.text] = np;
            sh.status = 0;
            return;
        }
    }

    // Після тіла циклу: true — вийти з циклу
    static bool loopControl(Shell& sh) {
        if (sh.breakN) {
            sh.breakN--;
            return true;
        }
        if (sh.continueN) {
            sh.continueN--;
            if (sh.continueN)
                return true; // continue N — до зовнішнього циклу
            return false;
        }
        return sh.quit || sh.returning || (sh.interrupted && sh.interrupted());
    }
};

std::string Shell::expand(const std::string& line, bool value) {
    return Exec::expand(*this, line, false, value);
}

bool Shell::stopping() {
    if (interrupted && interrupted()) {
        status = 130;
        return true;
    }
    return quit || breakN || continueN || returning;
}

// 0 — ок, 1 — незакінчено, 2 — помилка (err)
static int parse(const std::string& text, List& prog, std::string& err) {
    std::vector<Seg> segs;
    if (lex(text, segs) == Lex::Incomplete)
        return 1;
    Parser p(segs);
    prog = p.program();
    if (p.incomplete)
        return 1;
    if (!p.err.empty()) {
        err = p.err;
        return 2;
    }
    return 0;
}

bool Shell::stackLow() {
    if (nilka::os::stackLeft() >= STACK_RESERVE)
        return false;
    fail("sh: nesting too deep\n");
    return true;
}

bool Shell::runProgram(const std::string& text) {
    if (stackLow())
        return false;
    List prog;
    std::string err;
    const int r = parse(text, prog, err);
    if (r == 1) {
        fail("sh: syntax error: unexpected end of input\n");
        status = 2;
        return false;
    }
    if (r == 2) {
        fail("sh: syntax error: %s\n", err.c_str());
        status = 2;
        return false;
    }
    std::string next;
    std::string* const outer = tail;
    const std::string first = text.substr(0, text.find(' '));
    const bool simple = text.find_first_of(";|&<>(){}$`=\n") == std::string::npos && !functions.count(first) && !aliases.count(first);
    tail = simple ? &next : nullptr;
    Exec::runList(*this, prog);
    tail = outer;
    if (!next.empty())
        runSub(next);
    return true;
}

bool Shell::needsMore(const std::string& text) {
    List prog;
    std::string err;
    return parse(text, prog, err) == 1;
}

void runFunction(Shell& sh, const std::shared_ptr<Node>& f, const Args& args) {
    if (sh.funcDepth >= 64) {
        sh.fail("sh: %s: function nesting too deep\n", args[0].c_str());
        return;
    }
    if (sh.stackLow())
        return;
    Args saved = sh.params;
    sh.params = args;
    sh.funcDepth++;
    sh.locals.emplace_back();
    sh.status = 0;
    Exec::runList(sh, f->lists[0]);
    for (auto it = sh.locals.back().rbegin(); it != sh.locals.back().rend(); ++it) { // local — відновити
        if (it->second.first)
            sh.env[it->first] = it->second.second;
        else
            sh.env.erase(it->first);
    }
    sh.locals.pop_back();
    sh.funcDepth--;
    sh.returning = false;
    sh.params = saved;
}

bool Shell::readInputLine(std::string& line) {
    line.clear();
    if (!in)
        return false;
    if (cursorFor != in) {
        cursorFor = in;
        cursorPos = 0;
    }
    if (cursorPos >= in->size())
        return false;
    size_t e = in->find('\n', cursorPos);
    if (e == std::string::npos)
        e = in->size();
    line.assign(*in, cursorPos, e - cursorPos);
    cursorPos = e + 1;
    if (!line.empty() && line.back() == '\r')
        line.pop_back();
    return true;
}

} // namespace shell
