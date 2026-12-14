// Вбудовані команди самої оболонки: alias unalias set trap local type command pushd popd dirs expr.
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include "cmdutil.h"
#include "system/users.h"

namespace shell {

namespace {

// alias [NAME[=TEXT]]...
void cmdAlias(Shell& sh, const Args& a) {
    if (a.size() == 1) {
        for (const auto& kv : sh.aliases)
            sh.o().printf("alias %s=%s\n", kv.first.c_str(), quoteArg(kv.second).c_str());
        return;
    }
    for (size_t i = 1; i < a.size(); i++) {
        const size_t eq = a[i].find('=');
        if (eq == std::string::npos) {
            const auto it = sh.aliases.find(a[i]);
            if (it == sh.aliases.end())
                sh.fail("alias: %s: not found\n", a[i].c_str());
            else
                sh.o().printf("alias %s=%s\n", it->first.c_str(), quoteArg(it->second).c_str());
        } else if (eq > 0) {
            sh.aliases[a[i].substr(0, eq)] = a[i].substr(eq + 1);
        }
    }
}

void cmdUnalias(Shell& sh, const Args& a) {
    if (a.size() == 2 && a[1] == "-a") {
        sh.aliases.clear();
        return;
    }
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++)
        if (!sh.aliases.erase(a[i]))
            sh.fail("unalias: %s: not found\n", a[i].c_str());
}

bool setOption(Shell& sh, const std::string& name, bool on) {
    if (name == "e" || name == "errexit")
        sh.errexit = on;
    else if (name == "x" || name == "xtrace")
        sh.xtrace = on;
    else if (name == "u" || name == "nounset")
        sh.nounset = on;
    else
        return false;
    return true;
}

// set [-eux] [+eux] [-o NAME] [+o NAME] [-- ARG...]; без аргументів — змінні; -o — стан опцій
void cmdSet(Shell& sh, const Args& a) {
    if (a.size() == 1) {
        for (const auto& kv : sh.env)
            sh.o().printf("%s=%s\n", kv.first.c_str(), quoteArg(kv.second).c_str());
        return;
    }
    for (size_t i = 1; i < a.size(); i++) {
        const std::string& w = a[i];
        if (w == "--") { // set -- A B C: нові $1 $2 ...
            Args p = {sh.params.empty() ? std::string("sh") : sh.params[0]};
            p.insert(p.end(), a.begin() + long(i + 1), a.end());
            sh.params = p;
            return;
        }
        if ((w == "-o" || w == "+o")) {
            if (i + 1 >= a.size()) {
                sh.o().printf("errexit  %s\nnounset  %s\nxtrace   %s\n", sh.errexit ? "on" : "off",
                              sh.nounset ? "on" : "off", sh.xtrace ? "on" : "off");
                return;
            }
            if (!setOption(sh, a[i + 1], w[0] == '-'))
                return sh.fail("set: %s: invalid option name\n", a[i + 1].c_str());
            i++;
            continue;
        }
        if (w.size() < 2 || (w[0] != '-' && w[0] != '+'))
            return sh.fail("usage: set [-eux] [+eux] [-o NAME] [-- ARG...]\n");
        for (size_t k = 1; k < w.size(); k++)
            if (!setOption(sh, std::string(1, w[k]), w[0] == '-'))
                return sh.fail("set: -%c: invalid option\n", w[k]);
    }
}

std::string sigName(std::string s) {
    for (char& c : s)
        c = char(toupper((unsigned char)c));
    if (s.compare(0, 3, "SIG") == 0)
        s.erase(0, 3);
    if (s == "0")
        return "EXIT";
    if (s == "2")
        return "INT";
    return s;
}

// trap ['CMD' | -] SIG...; без аргументів — список
void cmdTrap(Shell& sh, const Args& a) {
    if (a.size() == 1) {
        for (const auto& kv : sh.traps)
            sh.o().printf("trap -- %s %s\n", quoteArg(kv.second).c_str(), kv.first.c_str());
        return;
    }
    if (a.size() < 3)
        return sh.fail("usage: trap 'CMD' EXIT|INT...  |  trap - SIG...\n");
    for (size_t i = 2; i < a.size(); i++) {
        const std::string s = sigName(a[i]);
        if (s != "EXIT" && s != "INT")
            return sh.fail("trap: %s: only EXIT and INT\n", a[i].c_str());
        if (a[1] == "-")
            sh.traps.erase(s);
        else
            sh.traps[s] = a[1];
    }
}

// local NAME[=VALUE]... — лише у функції; на виході з функції — попереднє значення
void cmdLocal(Shell& sh, const Args& a) {
    if (sh.locals.empty())
        return sh.fail("local: can only be used in a function\n");
    for (size_t i = 1; i < a.size(); i++) {
        const size_t eq = a[i].find('=');
        const std::string name = a[i].substr(0, eq);
        auto& frame = sh.locals.back();
        const bool already = std::any_of(frame.begin(), frame.end(), [&](const auto& v) { return v.first == name; });
        if (!already) {
            const auto it = sh.env.find(name);
            frame.push_back({name, {it != sh.env.end(), it != sh.env.end() ? it->second : std::string()}});
        }
        sh.env[name] = eq == std::string::npos ? std::string() : a[i].substr(eq + 1);
    }
}

// Що це за ім'я: "alias", "function", "builtin", шлях або ""
std::string kindOf(Shell& sh, const std::string& name, std::string& detail) {
    const auto al = sh.aliases.find(name);
    if (al != sh.aliases.end()) {
        detail = al->second;
        return "alias";
    }
    if (sh.functions.count(name))
        return "function";
    if (findCommand(name))
        return "builtin";
    detail = sh.which(name);
    return detail.empty() ? "" : "file";
}

void cmdType(Shell& sh, const Args& a) {
    if (!need(sh, a, 1))
        return;
    for (size_t i = 1; i < a.size(); i++) {
        std::string d;
        const std::string k = kindOf(sh, a[i], d);
        if (k == "alias")
            sh.o().printf("%s is aliased to `%s'\n", a[i].c_str(), d.c_str());
        else if (k == "function")
            sh.o().printf("%s is a function\n", a[i].c_str());
        else if (k == "builtin")
            sh.o().printf("%s is a shell builtin\n", a[i].c_str());
        else if (k == "file")
            sh.o().printf("%s is %s\n", a[i].c_str(), d.c_str());
        else
            sh.fail("type: %s: not found\n", a[i].c_str());
    }
}

// command -v NAME... (як which, але й вбудовані/alias); command NAME ARGS — без функцій і alias
void cmdCommand(Shell& sh, const Args& a) {
    if (a.size() >= 3 && (a[1] == "-v" || a[1] == "-V")) {
        bool any = false;
        for (size_t i = 2; i < a.size(); i++) {
            std::string d;
            const std::string k = kindOf(sh, a[i], d);
            if (k.empty())
                continue;
            any = true;
            if (k == "alias")
                sh.o().printf("alias %s=%s\n", a[i].c_str(), quoteArg(d).c_str());
            else
                sh.o().printf("%s\n", k == "file" ? d.c_str() : a[i].c_str());
        }
        sh.status = any ? 0 : 1;
        return;
    }
    if (!need(sh, a, 1))
        return;
    std::string line = "\\" + quoteArg(a[1]); // \NAME — без alias
    for (size_t i = 2; i < a.size(); i++)
        line += " " + quoteArg(a[i]);
    const auto saved = sh.functions;
    sh.functions.clear(); // лише команди
    sh.runLine(line);
    sh.functions = saved;
}

void printDirs(Shell& sh) {
    std::string l = sh.cwd;
    for (auto it = sh.dirStack.rbegin(); it != sh.dirStack.rend(); ++it)
        l += " " + *it;
    sh.o().printf("%s\n", l.c_str());
}

bool changeDir(Shell& sh, const std::string& p) {
    if (!isDir(p)) {
        sh.fail("%s: %s: not a directory\n", sh.cmdName.c_str(), p.c_str());
        return false;
    }
    sh.env["OLDPWD"] = sh.cwd;
    sh.cwd = p;
    return true;
}

// pushd [DIR] — перейти, попередню — у стек (без аргументу — обміняти дві верхні)
void cmdPushd(Shell& sh, const Args& a) {
    if (a.size() < 2) {
        if (sh.dirStack.empty())
            return sh.fail("pushd: no other directory\n");
        const std::string top = sh.dirStack.back();
        const std::string cur = sh.cwd;
        if (!changeDir(sh, top))
            return;
        sh.dirStack.back() = cur;
    } else {
        const std::string cur = sh.cwd;
        if (!changeDir(sh, sh.resolve(a[1])))
            return;
        sh.dirStack.push_back(cur);
    }
    printDirs(sh);
}

void cmdPopd(Shell& sh, const Args&) {
    if (sh.dirStack.empty())
        return sh.fail("popd: directory stack empty\n");
    const std::string top = sh.dirStack.back();
    sh.dirStack.pop_back();
    if (changeDir(sh, top))
        printDirs(sh);
}

void cmdDirs(Shell& sh, const Args& a) {
    if (a.size() > 1 && a[1] == "-c")
        sh.dirStack.clear();
    else
        printDirs(sh);
}

// ---------------------------------------------------------------- expr
// expr ARG...: | & = != < <= > >= + - * / % ( ) length STR, substr STR POS LEN, index STR CHARS; результат 0 або "" — $? 1
struct Expr {
    const Args& a;
    size_t i = 1;
    bool bad = false;

    bool isInt(const std::string& s, long long& v) const {
        if (s.empty())
            return false;
        char* e;
        v = strtoll(s.c_str(), &e, 10);
        return *e == 0 && (isdigit((unsigned char)s[0]) || ((s[0] == '-' || s[0] == '+') && s.size() > 1));
    }
    bool at(const char* op) const {
        return i < a.size() && a[i] == op;
    }
    std::string num(long long v) const {
        return std::to_string(v);
    }
    std::string orE() {
        std::string l = andE();
        while (at("|")) {
            i++;
            const std::string r = andE();
            l = (l.empty() || l == "0") ? r : l;
        }
        return l;
    }
    std::string andE() {
        std::string l = cmp();
        while (at("&")) {
            i++;
            const std::string r = cmp();
            l = (l.empty() || l == "0" || r.empty() || r == "0") ? "0" : l;
        }
        return l;
    }
    std::string cmp() {
        std::string l = add();
        for (;;) {
            static const char* ops[] = {"=", "==", "!=", "<", "<=", ">", ">="};
            const char* op = nullptr;
            for (const char* o : ops)
                if (at(o))
                    op = o;
            if (!op)
                return l;
            i++;
            const std::string r = add();
            long long x, y;
            int c;
            if (isInt(l, x) && isInt(r, y))
                c = x < y ? -1 : x > y ? 1 : 0;
            else
                c = l.compare(r) < 0 ? -1 : l.compare(r) > 0 ? 1 : 0;
            bool v = false;
            if (!strcmp(op, "=") || !strcmp(op, "=="))
                v = c == 0;
            else if (!strcmp(op, "!="))
                v = c != 0;
            else if (!strcmp(op, "<"))
                v = c < 0;
            else if (!strcmp(op, "<="))
                v = c <= 0;
            else if (!strcmp(op, ">"))
                v = c > 0;
            else
                v = c >= 0;
            l = v ? "1" : "0";
        }
    }
    std::string arith(std::string l, std::string (Expr::*next)(), const char* o1, const char* o2, const char* o3) {
        for (;;) {
            const char* op = at(o1) ? o1 : at(o2) ? o2 : (o3 && at(o3)) ? o3 : nullptr;
            if (!op)
                return l;
            i++;
            const std::string r = (this->*next)();
            long long x, y;
            if (!isInt(l, x) || !isInt(r, y)) {
                bad = true;
                return "";
            }
            if ((op[0] == '/' || op[0] == '%') && y == 0) {
                bad = true;
                return "";
            }
            l = num(op[0] == '+' ? x + y : op[0] == '-' ? x - y : op[0] == '*' ? x * y : op[0] == '/' ? x / y : x % y);
        }
    }
    std::string add() {
        return arith(mul(), &Expr::mul, "+", "-", nullptr);
    }
    std::string mul() {
        return arith(prim(), &Expr::prim, "*", "/", "%");
    }
    std::string take() {
        if (i >= a.size()) {
            bad = true;
            return "";
        }
        return a[i++];
    }
    std::string prim() {
        if (at("(")) {
            i++;
            const std::string v = orE();
            if (!at(")"))
                bad = true;
            else
                i++;
            return v;
        }
        if (at("length") && i + 1 < a.size()) {
            i++;
            return num((long long)take().size());
        }
        if (at("substr") && i + 3 < a.size()) {
            i++;
            const std::string s = take();
            long long p = atoll(take().c_str()), n = atoll(take().c_str());
            if (p < 1 || n < 1 || size_t(p) > s.size())
                return "";
            return s.substr(size_t(p - 1), size_t(n));
        }
        if (at("index") && i + 2 < a.size()) {
            i++;
            const std::string s = take(), chars = take();
            const size_t k = s.find_first_of(chars);
            return num(k == std::string::npos ? 0 : (long long)k + 1);
        }
        return take();
    }
};

void cmdExpr(Shell& sh, const Args& a) {
    if (a.size() < 2) {
        sh.fail("usage: expr EXPRESSION\n");
        sh.status = 2;
        return;
    }
    Expr e{a};
    const std::string v = e.orE();
    if (e.bad || e.i != a.size()) {
        sh.fail("expr: syntax error\n");
        sh.status = 2;
        return;
    }
    sh.o().printf("%s\n", v.c_str());
    sh.status = (v.empty() || v == "0") ? 1 : 0;
}

} // namespace

// cd [DIR | -] — без аргументу додому ($HOME), "-" — у попередню ($OLDPWD)
void cmdCdImpl(Shell& sh, const Args& a) {
    std::string p;
    if (a.size() < 2) {
        p = sh.getenv("HOME").empty() ? "/" : sh.getenv("HOME");
    } else if (a[1] == "-") {
        p = sh.getenv("OLDPWD");
        if (p.empty())
            return sh.fail("cd: OLDPWD not set\n");
        sh.o().printf("%s\n", p.c_str());
    } else {
        p = sh.resolve(a[1]);
    }
    changeDir(sh, p);
}

extern const Command SHELL_COMMANDS[] = {
    {"alias", "alias [NAME[=TEXT]]...  (\\NAME — without alias)", cmdAlias},
    {"unalias", "unalias NAME... | -a", cmdUnalias},
    {"set", "set [-eux] [+eux] [-o NAME] [-- ARG...]  (-e exit on error, -x trace, -u unset variables are errors)", cmdSet},
    {"trap", "trap 'CMD' EXIT|INT  |  trap - SIG  |  trap", cmdTrap},
    {"local", "local NAME[=VALUE]...  (in a function)", cmdLocal},
    {"type", "type NAME...", cmdType},
    {"command", "command -v NAME...  |  command NAME [ARG...]", cmdCommand},
    {"pushd", "pushd [DIR]", cmdPushd},
    {"popd", "popd", cmdPopd},
    {"dirs", "dirs [-c]", cmdDirs},
    {"expr", "expr ARG...  (+ - * / % = != < <= > >= & | ( ) length substr index)", cmdExpr},
};
extern const size_t SHELL_COMMANDS_COUNT = sizeof(SHELL_COMMANDS) / sizeof(SHELL_COMMANDS[0]);

} // namespace shell
