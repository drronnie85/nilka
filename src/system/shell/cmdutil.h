#pragma once
// Спільне для файлів з командами (commands*.cpp): розбір прапорців, usage, вхід (файл або конвеєр).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include <nilka.h>

#include "commands.h"

namespace shell {

// Прапорці на кшталт -l, -r, -n 10; решта — операнди. withValue — прапорці зі значенням ("n", "dfk"):
// -n 10, -n10, -d: — значення: value(буква). На стеку кожної команди: масив на 128 рядків тут коштував 3 КБ
struct Opts {
    std::string flags;
    Args rest;
    int n = -1;
    std::vector<std::pair<char, std::string>> values;
    bool has(char f) const {
        return flags.find(f) != std::string::npos;
    }
    const std::string& value(char f) const {
        static const std::string none;
        for (size_t i = values.size(); i--;) // останнє задане
            if (values[i].first == f)
                return values[i].second;
        return none;
    }
};

inline Opts parseOpts(const Args& a, const char* withValue = "") {
    Opts o;
    bool opts = true;
    for (size_t i = 1; i < a.size(); i++) {
        const std::string& s = a[i];
        if (opts && s == "--") {
            opts = false;
        } else if (opts && s.size() > 1 && s[0] == '-' && s[1] >= '0' && s[1] <= '9') {
            if (strchr(withValue, 'n')) // head -5 = head -n 5
                o.n = atoi(s.c_str() + 1);
            else
                o.rest.push_back(s); // від'ємне число
        } else if (opts && s.size() > 1 && s[0] == '-') {
            for (size_t k = 1; k < s.size(); k++) {
                const char f = s[k];
                o.flags += f;
                if (strchr(withValue, f)) {
                    std::string v = s.substr(k + 1);
                    if (v.empty() && i + 1 < a.size())
                        v = a[++i];
                    o.values.emplace_back(f, v);
                    if (f == 'n')
                        o.n = atoi(v.c_str());
                    break;
                }
            }
        } else {
            o.rest.push_back(s);
        }
    }
    return o;
}

inline bool usage(Shell& sh, const Args& a) {
    const Command* c = findCommand(a[0]);
    sh.fail("usage: %s\n", c ? c->usage : a[0].c_str());
    return false;
}

inline bool need(Shell& sh, const Args& a, size_t n) {
    return a.size() > n ? true : usage(sh, a);
}

inline bool isDir(const std::string& p) {
    if (p == "/")
        return true;
    nilka::fs::Entry e;
    return nilka::fs::stat(p, e) && e.dir;
}

// Вхід команди: файл, або stdin (конвеєр / < файл) — ім'я "-" чи порожнє
class Input {
public:
    ~Input() {
        close();
    }
    void close() {
        if (f)
            fclose(f);
        f = nullptr;
    }
    bool open(Shell& sh, const std::string& name) {
        if (name.empty() || name == "-") {
            if (!sh.in) {
                sh.fail("%s: no input (give a file or use a pipe)\n", sh.cmdName.c_str());
                return false;
            }
            s = sh.in;
            return true;
        }
        const std::string path = sh.resolve(name);
        f = nilka::fs::open(path, "rb");
        if (!f)
            sh.fail("%s: %s: %s\n", sh.cmdName.c_str(), name.c_str(), openError(path));
        return f != nullptr;
    }
    // Рядок без '\n' (і '\r'); false — кінець
    bool getline(std::string& line) {
        line.clear();
        if (s) {
            if (pos >= s->size())
                return false;
            size_t e = s->find('\n', pos);
            if (e == std::string::npos)
                e = s->size();
            line.assign(*s, pos, e - pos);
            pos = e + 1;
        } else {
            int c;
            bool any = false;
            while ((c = fgetc(f)) != EOF) {
                any = true;
                if (c == '\n')
                    break;
                line += char(c);
            }
            if (!any)
                return false;
        }
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        return true;
    }
    size_t read(char* buf, size_t n) {
        if (s) {
            const size_t k = pos < s->size() ? (s->size() - pos < n ? s->size() - pos : n) : 0;
            memcpy(buf, s->data() + pos, k);
            pos += k;
            return k;
        }
        return fread(buf, 1, n, f);
    }
    FILE* file() const {
        return f;
    }

private:
    FILE* f = nullptr;
    const std::string* s = nullptr;
    size_t pos = 0;
};

// Операнди-файли команди; немає — stdin (один порожній)
inline Args inputs(const Opts& o) {
    return o.rest.empty() ? Args{""} : o.rest;
}

} // namespace shell
