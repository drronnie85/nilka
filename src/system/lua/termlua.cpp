// Інтерактивні консольні програми: io.read / io.lines() з термінала (telnet, USB-COM) і модуль term
// (клавіші, курсор, кольори ANSI). Байти дає Context::readByte (Shell::readByte); без термінала (консоль
// luarunner на екрані) io.read відкриває діалог ui.input.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include <lua.hpp>
#include <nilka.h>

#include "runtime.h"
#include "system/shell/shell.h"

namespace luart {

namespace {

const char TERM_KEY = 0; // реєстр: таблиця стану term (used, alt)

void out(lua_State* L, const char* s, size_t n) {
    if (shell::Output* o = context(L)->out)
        o->write(s, n);
}

void out(lua_State* L, const char* s) {
    out(L, s, strlen(s));
}

// Позначити, що програма чіпала екран: наприкінці — скинути кольори, показати курсор, вийти з alt-екрана
void markUsed(lua_State* L, const char* field = "used") {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &TERM_KEY);
    lua_pushboolean(L, 1);
    lua_setfield(L, -2, field);
    lua_pop(L, 1);
}

bool interactive(lua_State* L) {
    return bool(context(L)->readByte);
}

// Байт з термінала: -1 — час вийшов; ^C / розрив / зупинка — Lua-помилка "interrupted"
int readByte(lua_State* L, int timeoutMs) {
    Context* c = context(L);
    const uint32_t start = nilka::os::millis();
    for (;;) {
        int slice = 100;
        if (timeoutMs >= 0) {
            const int left = timeoutMs - int(nilka::os::millis() - start);
            if (left <= 0)
                slice = 0;
            else if (left < slice)
                slice = left;
        }
        const int b = c->readByte(slice);
        c->lastYield = nilka::os::millis();
        if (b == -2 || c->killed)
            luaL_error(L, "interrupted");
        if (b >= 0)
            return b;
        if (timeoutMs >= 0 && int(nilka::os::millis() - start) >= timeoutMs)
            return -1;
    }
}

// Клавіша як рядок: символ ("a", "я"), "enter", "backspace", "tab", "esc", "up"..., "ctrl+d", "f1"...; nil — час вийшов
bool readKey(lua_State* L, int timeoutMs, std::string& key) {
    const int c = readByte(L, timeoutMs);
    if (c < 0)
        return false;
    key.clear();
    if (c == 27) {
        const int n = readByte(L, 40);
        if (n < 0) {
            key = "esc";
            return true;
        }
        if (n != '[' && n != 'O') {
            key = std::string("alt+") + char(n);
            return true;
        }
        std::string params;
        int f;
        while ((f = readByte(L, 40)) >= 0 && (f < 0x40 || f > 0x7E))
            params += char(f);
        if (f < 0) {
            key = "esc";
            return true;
        }
        const int p = atoi(params.c_str());
        switch (f) {
            case 'A': key = "up"; break;
            case 'B': key = "down"; break;
            case 'C': key = "right"; break;
            case 'D': key = "left"; break;
            case 'H': key = "home"; break;
            case 'F': key = "end"; break;
            case 'Z': key = "shift+tab"; break;
            case 'P': key = "f1"; break;
            case 'Q': key = "f2"; break;
            case 'R': key = "f3"; break;
            case 'S': key = "f4"; break;
            case 't': { // ESC [ 8 ; рядки ; стовпці t — вікно змінилось (telnet NAWS, shell::Terminal::resize)
                int r = 0, cl = 0;
                if (sscanf(params.c_str(), "8;%d;%d", &r, &cl) == 2 && r > 0 && cl > 0) {
                    Context* ctx = context(L);
                    ctx->env["COLUMNS"] = std::to_string(cl);
                    ctx->env["LINES"] = std::to_string(r);
                    key = "resize";
                }
                break;
            }
            case '~': {
                static const struct {
                    int code;
                    const char* name;
                } map[] = {{1, "home"}, {7, "home"}, {4, "end"}, {8, "end"}, {2, "insert"}, {3, "delete"}, {5, "pgup"},
                           {6, "pgdn"}, {11, "f1"}, {12, "f2"}, {13, "f3"}, {14, "f4"}, {15, "f5"}, {17, "f6"},
                           {29, "shift+f6"}, // PuTTY
                           {18, "f7"}, {19, "f8"}, {20, "f9"}, {21, "f10"}, {23, "f11"}, {24, "f12"}};
                for (const auto& m : map)
                    if (m.code == p)
                        key = m.name;
                break;
            }
            default:
                break;
        }
        // F-клавіші з модифікатором: ESC [ 17 ; 2 ~, ESC [ 1 ; 2 P — "shift+f6", "ctrl+f1"
        const size_t semi = params.find(';');
        if (key[0] == 'f' && key.size() > 1 && semi != std::string::npos) {
            const int m = atoi(params.c_str() + semi + 1) - 1;
            if (m > 0)
                key = std::string(m & 4 ? "ctrl+" : "") + (m & 2 ? "alt+" : "") + (m & 1 ? "shift+" : "") + key;
        }
        if (key.empty())
            key = "unknown";
        return true;
    }
    if (c == '\r') {
        key = "enter";
    } else if (c == '\t') {
        key = "tab";
    } else if (c == 127 || c == 8) {
        key = "backspace";
    } else if (c < 32) {
        key = std::string("ctrl+") + char('a' + c - 1);
    } else if (c >= 0xC0) { // UTF-8: решта байтів символу
        key = char(c);
        const int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
        for (int i = 0; i < more; i++) {
            const int b = readByte(L, 40);
            if (b < 0)
                break;
            key += char(b);
        }
    } else {
        key = char(c);
    }
    return true;
}

// Відлуння вводу — лише з термінала (stdin з конвеєра не повторюється)
void echo(lua_State* L, const char* s) {
    if (context(L)->termEcho)
        out(L, s);
}

void echo(lua_State* L, const char* s, size_t n) {
    if (context(L)->termEcho)
        out(L, s, n);
}

// Рядок з відлунням і Backspace. false — ^D на порожньому рядку (кінець вводу)
bool readLine(lua_State* L, std::string& line) {
    line.clear();
    std::string k;
    for (;;) {
        readKey(L, -1, k);
        if (k == "enter") {
            echo(L, "\n");
            return true;
        }
        if (k == "ctrl+d" && line.empty()) {
            echo(L, "\n");
            return false;
        }
        if (k == "backspace" || k == "ctrl+u") {
            do {
                if (line.empty())
                    break;
                size_t i = line.size() - 1;
                while (i > 0 && (uint8_t(line[i]) & 0xC0) == 0x80)
                    i--;
                line.erase(i);
                echo(L, "\b \b");
            } while (k == "ctrl+u");
            continue;
        }
        if (k.size() == 1 && uint8_t(k[0]) >= 32 && k[0] != 127) {
            line += k;
            echo(L, k.data(), k.size());
        } else if (k.size() > 1 && uint8_t(k[0]) >= 0xC0) {
            line += k;
            echo(L, k.data(), k.size());
        }
    }
}

// Без термінала: діалог ui.input(title) -> рядок | nil
int dialogLine(lua_State* L, const char* title) {
    lua_getglobal(L, "ui");
    lua_getfield(L, -1, "input");
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        lua_pushnil(L);
        return 1;
    }
    lua_pushstring(L, title && *title ? title : "Lua");
    lua_call(L, 1, 1);
    return 1;
}

// Один формат io.read: "l", "L", "n", "a" (до ^D), число — стільки символів
int readOne(lua_State* L, int arg) {
    if (!interactive(L)) {
        dialogLine(L, nullptr);
        if (lua_isstring(L, -1) && lua_type(L, arg) == LUA_TSTRING) {
            const char* f = lua_tostring(L, arg);
            if (*f == '*')
                f++;
            if (*f == 'n') {
                lua_Number v = lua_tonumber(L, -1);
                lua_pop(L, 1);
                lua_pushnumber(L, v);
            } else if (*f == 'L') {
                lua_pushliteral(L, "\n");
                lua_concat(L, 2);
            }
        }
        return 1;
    }
    std::string line;
    if (lua_type(L, arg) == LUA_TNUMBER) {
        const lua_Integer n = lua_tointeger(L, arg);
        std::string s, k;
        for (lua_Integer i = 0; i < n; i++) {
            readKey(L, -1, k);
            if (k == "ctrl+d")
                break;
            s += k == "enter" ? "\n" : k == "tab" ? "\t" : k;
        }
        if (s.empty() && n > 0)
            lua_pushnil(L);
        else
            lua_pushlstring(L, s.data(), s.size());
        return 1;
    }
    const char* f = luaL_optstring(L, arg, "l");
    if (*f == '*')
        f++;
    if (*f == 'a' && context(L)->pipeIn) { // конвеєр: байти як є (без перекодування рядків)
        auto& p = *context(L)->pipeIn;
        const size_t from = p.second < p.first.size() ? p.second : p.first.size();
        lua_pushlstring(L, p.first.data() + from, p.first.size() - from);
        p.second = p.first.size();
        return 1;
    }
    if (*f == 'a') {
        std::string all;
        while (readLine(L, line))
            all += line + "\n";
        lua_pushlstring(L, all.data(), all.size());
        return 1;
    }
    if (!readLine(L, line)) {
        lua_pushnil(L);
        return 1;
    }
    if (*f == 'n') {
        char* end = nullptr;
        const double v = strtod(line.c_str(), &end);
        if (end == line.c_str())
            lua_pushnil(L);
        else if (v == double(lua_Integer(v)) && line.find_first_of(".eE") == std::string::npos)
            lua_pushinteger(L, lua_Integer(v));
        else
            lua_pushnumber(L, v);
        return 1;
    }
    if (*f == 'L')
        line += "\n";
    lua_pushlstring(L, line.data(), line.size());
    return 1;
}

// io.read(...) — з термінала
int io_read(lua_State* L) {
    const int n = lua_gettop(L);
    if (n == 0)
        return readOne(L, 1);
    for (int i = 1; i <= n; i++) {
        readOne(L, i);
        if (lua_isnil(L, -1))
            return i;
    }
    return n;
}

// io.lines() без файлу — рядки з термінала; з файлом — стандартна (upvalue)
int lines_iter(lua_State* L) {
    return readOne(L, 0);
}

int io_lines(lua_State* L) {
    if (lua_gettop(L) == 0 || lua_isnil(L, 1)) {
        lua_pushcfunction(L, lines_iter);
        return 1;
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

// ---------------------------------------------------------------- term

int t_getkey(lua_State* L) {
    if (!interactive(L))
        return luaL_error(L, "term.getkey: no terminal (run from telnet or USB console)");
    const int timeout = lua_isnoneornil(L, 1) ? -1 : int(luaL_checkinteger(L, 1));
    std::string k;
    if (!readKey(L, timeout, k))
        return 0;
    lua_pushlstring(L, k.data(), k.size());
    return 1;
}

int t_readline(lua_State* L) {
    const char* prompt = luaL_optstring(L, 1, "");
    if (!interactive(L))
        return dialogLine(L, prompt);
    out(L, prompt);
    std::string line;
    if (!readLine(L, line))
        return 0;
    lua_pushlstring(L, line.data(), line.size());
    return 1;
}

// term.getpass([prompt]) -> рядок без відлуння (пароль) | nil (^D, немає термінала)
int t_getpass(lua_State* L) {
    const char* prompt = luaL_optstring(L, 1, "Password: ");
    if (!interactive(L))
        return 0;
    out(L, prompt);
    Context* c = context(L);
    const bool echoWas = c->termEcho;
    c->termEcho = false;
    std::string line;
    const bool ok = readLine(L, line); // ^C — Lua-помилка (переривання): відлуння вже не потрібне
    c->termEcho = echoWas;
    out(L, "\n");
    if (!ok)
        return 0;
    lua_pushlstring(L, line.data(), line.size());
    return 1;
}

// term.isatty([fd = 1]) -> bool: 0 — ввід з термінала (не конвеєр), 1 — вивід на термінал
int t_isatty(lua_State* L) {
    const int fd = int(luaL_optinteger(L, 1, 1));
    Context* c = context(L);
    lua_pushboolean(L, fd == 0 ? (bool(c->readByte) && !c->pipeIn) : c->outTty);
    return 1;
}

// term.stdin() -> "tty" (термінал), "pipe" (конвеєр / <), "none" (немає вводу: фонова команда, консоль на екрані)
int t_stdin(lua_State* L) {
    Context* c = context(L);
    lua_pushstring(L, c->pipeIn ? "pipe" : c->readByte ? "tty" : "none");
    return 1;
}

int t_write(lua_State* L) {
    const int n = lua_gettop(L);
    for (int i = 1; i <= n; i++) {
        size_t len;
        const char* s = luaL_tolstring(L, i, &len);
        out(L, s, len);
        lua_pop(L, 1);
    }
    return 0;
}

// Розмір: $COLUMNS/$LINES (telnet повідомляє розмір сам), інакше запит позиції курсора після переходу в кут
// (ESC [ 6 n -> ESC [ рядок ; стовпець R); немає відповіді — 80x24
int t_size(lua_State* L) {
    int cols = 80, rows = 24;
    Context* ctx = context(L);
    const auto ce = ctx->env.find("COLUMNS"), le = ctx->env.find("LINES");
    const int ec = ce != ctx->env.end() ? atoi(ce->second.c_str()) : 0;
    const int er = le != ctx->env.end() ? atoi(le->second.c_str()) : 0;
    if (ec > 0 && er > 0) {
        cols = ec;
        rows = er;
    } else if (interactive(L)) {
        out(L, "\x1b" "7\x1b[999;999H\x1b[6n\x1b" "8");
        std::string resp;
        const uint32_t start = nilka::os::millis();
        int b;
        while (nilka::os::millis() - start < 400 && (b = readByte(L, 400)) >= 0) {
            if (b == 27)
                resp.clear();
            resp += char(b);
            if (b == 'R')
                break;
        }
        int r = 0, c = 0;
        if (sscanf(resp.c_str(), "\x1b[%d;%dR", &r, &c) == 2 && r > 0 && c > 0) {
            rows = r;
            cols = c;
        }
    }
    lua_pushinteger(L, cols);
    lua_pushinteger(L, rows);
    return 2;
}

int t_clear(lua_State* L) {
    markUsed(L);
    out(L, "\x1b[2J\x1b[H");
    return 0;
}

int t_clear_line(lua_State* L) {
    out(L, "\r\x1b[2K");
    return 0;
}

int t_move(lua_State* L) {
    char b[32];
    snprintf(b, sizeof(b), "\x1b[%d;%dH", int(luaL_checkinteger(L, 2)), int(luaL_checkinteger(L, 1)));
    out(L, b);
    return 0;
}

int t_cursor(lua_State* L) {
    markUsed(L);
    out(L, lua_toboolean(L, 1) ? "\x1b[?25h" : "\x1b[?25l");
    return 0;
}

int t_alt(lua_State* L) {
    markUsed(L);
    markUsed(L, "alt");
    out(L, lua_toboolean(L, 1) ? "\x1b[?1049h" : "\x1b[?1049l");
    return 0;
}

// Колір: назва ("red", "bright_blue", "default"), 0..255 (палітра 256) або 0xRRGGBB (> 255)
void colorCode(lua_State* L, int arg, bool bg, std::string& seq) {
    if (lua_isnoneornil(L, arg))
        return;
    char b[32];
    if (lua_type(L, arg) == LUA_TNUMBER) {
        const lua_Integer v = lua_tointeger(L, arg);
        if (v >= 0 && v <= 255)
            snprintf(b, sizeof(b), "\x1b[%d;5;%dm", bg ? 48 : 38, int(v));
        else
            snprintf(b, sizeof(b), "\x1b[%d;2;%d;%d;%dm", bg ? 48 : 38, int((v >> 16) & 255), int((v >> 8) & 255),
                     int(v & 255));
        seq += b;
        return;
    }
    static const char* const names[] = {"black", "red", "green", "yellow", "blue", "magenta", "cyan", "white"};
    const char* s = luaL_checkstring(L, arg);
    const bool bright = strncmp(s, "bright_", 7) == 0;
    const char* n = bright ? s + 7 : s;
    if (!strcmp(n, "default")) {
        snprintf(b, sizeof(b), "\x1b[%dm", bg ? 49 : 39);
        seq += b;
        return;
    }
    for (int i = 0; i < 8; i++)
        if (!strcmp(n, names[i])) {
            snprintf(b, sizeof(b), "\x1b[%dm", (bg ? 40 : 30) + (bright ? 60 : 0) + i);
            seq += b;
            return;
        }
    luaL_error(L, "term.color: unknown color '%s'", s);
}

int t_color(lua_State* L) {
    markUsed(L);
    std::string seq;
    colorCode(L, 1, false, seq);
    colorCode(L, 2, true, seq);
    out(L, seq.data(), seq.size());
    return 0;
}

// term.style("bold", "underline", ...) — "reset", "bold", "dim", "italic", "underline", "blink", "reverse"
int t_style(lua_State* L) {
    markUsed(L);
    static const struct {
        const char* name;
        int code;
    } map[] = {{"reset", 0}, {"bold", 1}, {"dim", 2}, {"italic", 3}, {"underline", 4}, {"blink", 5}, {"reverse", 7}};
    std::string seq;
    for (int i = 1; i <= lua_gettop(L); i++) {
        const char* s = luaL_checkstring(L, i);
        bool ok = false;
        for (const auto& m : map)
            if (!strcmp(s, m.name)) {
                seq += "\x1b[" + std::to_string(m.code) + "m";
                ok = true;
            }
        if (!ok)
            return luaL_error(L, "term.style: unknown style '%s'", s);
    }
    out(L, seq.data(), seq.size());
    return 0;
}

int t_reset(lua_State* L) {
    out(L, "\x1b[0m");
    return 0;
}

// Кінець скрипта (__gc таблиці стану): повернути термінал до ладу
int t_gc(lua_State* L) {
    lua_getfield(L, 1, "used");
    const bool used = lua_toboolean(L, -1);
    lua_getfield(L, 1, "alt");
    const bool alt = lua_toboolean(L, -1);
    lua_pop(L, 2);
    if (alt)
        out(L, "\x1b[?1049l");
    if (used)
        out(L, "\x1b[0m\x1b[?25h");
    return 0;
}

} // namespace

void openTermIo(lua_State* L) {
    // стан term з __gc — спрацює при lua_close
    lua_newtable(L);
    lua_newtable(L);
    lua_pushcfunction(L, t_gc);
    lua_setfield(L, -2, "__gc");
    lua_setmetatable(L, -2);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &TERM_KEY);

    lua_getglobal(L, "io");
    lua_pushcfunction(L, io_read);
    lua_setfield(L, -2, "read");
    lua_getfield(L, -1, "lines"); // уже з підміною шляхів (wrap)
    lua_pushcclosure(L, io_lines, 1);
    lua_setfield(L, -2, "lines");
    lua_pop(L, 1);
}

static void openTerm(lua_State* L) {
    static const luaL_Reg fns[] = {{"getkey", t_getkey}, {"readline", t_readline}, {"getpass", t_getpass}, {"write", t_write}, {"size", t_size},
                                   {"clear", t_clear}, {"clear_line", t_clear_line}, {"move", t_move},
                                   {"cursor", t_cursor}, {"alt_screen", t_alt}, {"color", t_color}, {"style", t_style},
                                   {"reset", t_reset}, {"isatty", t_isatty}, {"stdin", t_stdin}, {nullptr, nullptr}};
    luaL_newlib(L, fns);
    lua_pushboolean(L, interactive(L));
    lua_setfield(L, -2, "available");
    lua_setglobal(L, "term");
}

extern const Module TERM_MODULES[];
const Module TERM_MODULES[] = {
    {"term", openTerm},
    {nullptr, nullptr},
};

} // namespace luart
