// Lua як команда оболонки: io.stdout / io.stderr — потоки оболонки (працюють > 2> 2>&1 і конвеєри),
// os.execute(cmd) і io.popen(cmd [, "r"|"w"]) — команда в новій оболонці (як sh -c: cwd і змінні — копії скрипта).
// popen("r") виконує команду одразу й читає її вивід з пам'яті; popen("w") збирає записане і віддає команді як
// stdin при close(). close() / os.execute -> true|nil, "exit", код — як у Lua 5.4.
#include <string>

#include <lua.hpp>

#include "runtime.h"
#include "system/shell/shell.h"

namespace luart {

namespace {

class CaptureOut : public shell::Output {
public:
    void write(const char* s, size_t n) override {
        if (data.size() + n <= 4 * 1024 * 1024)
            data.append(s, n);
    }
    std::string data;
};

class NullOut : public shell::Output {
public:
    void write(const char*, size_t) override {
    }
};

shell::Output* errOut(Context* c) {
    return c->err ? c->err : c->out;
}

// write(fd, ...) — 1: stdout, 2: stderr
int l_writeFd(lua_State* L) {
    Context* c = context(L);
    shell::Output* out = luaL_checkinteger(L, 1) == 2 ? errOut(c) : c->out;
    const int n = lua_gettop(L);
    for (int i = 2; i <= n; i++) {
        size_t len;
        const char* s = luaL_checklstring(L, i, &len);
        if (out)
            out->write(s, len);
    }
    return 0;
}

// exec(cmd [, stdin [, capture]]) -> вивід (capture) або nil, код
int l_exec(lua_State* L) {
    size_t cn, inN = 0;
    const char* cmd = luaL_checklstring(L, 1, &cn);
    const char* inS = luaL_optlstring(L, 2, nullptr, &inN);
    const bool capture = lua_toboolean(L, 3);
    Context* c = context(L);
    int code;
    {
        const std::string input = inS ? std::string(inS, inN) : std::string();
        CaptureOut so;
        NullOut none;
        shell::Output* term = errOut(c) ? errOut(c) : &none;
        shell::Output* out = capture ? &so : c->out ? c->out : &none;
        // Не захоплюємо й без stdin — дочірня програма отримує термінал (nano, less з lc)
        std::function<int(int)> tty;
        if (!capture && !inS && !c->pipeIn)
            tty = c->readByte;
        code = shell::Shell::runChild(std::string(cmd, cn), *term, out, inS ? &input : nullptr, c->cwd, c->env,
                                      c->aborted, tty);
        if (capture)
            lua_pushlstring(L, so.data.data(), so.data.size());
        else
            lua_pushnil(L);
    }
    lua_pushinteger(L, code);
    return 2;
}

const char STREAMS[] = R"lua(
local write = ...
local function stream(fd, name)
    local s = {}
    function s:write(...) write(fd, ...) return self end
    function s:flush() return self end
    function s:setvbuf() return true end
    function s:seek() return nil, "Illegal seek" end
    function s:close() return nil, "cannot close standard file" end
    return setmetatable(s, {__name = "FILE*", __tostring = function() return "file (" .. name .. ")" end})
end
return {stdout = stream(1, "stdout"), stderr = stream(2, "stderr")}
)lua";

const char POPEN[] = R"lua(
local exec = ...

local function status(code)
    if code == 0 then return true, "exit", 0 end
    return nil, "exit", code
end

-- Файл для читання з рядка (вивід команди)
local function reader(data, code)
    local f, pos, closed = {}, 1, false
    local function one(fmt)
        if closed then error("attempt to use a closed file", 3) end
        if math.type(fmt) == "integer" then
            if pos > #data then return nil end
            local s = data:sub(pos, pos + fmt - 1)
            pos = pos + #s
            return s
        end
        local c = tostring(fmt):gsub("^%*", ""):sub(1, 1)
        if c == "a" then
            local s = data:sub(pos)
            pos = #data + 1
            return s
        elseif c == "l" or c == "L" then
            if pos > #data then return nil end
            local e = data:find("\n", pos, true)
            local s
            if e then
                s = data:sub(pos, c == "L" and e or e - 1)
                pos = e + 1
            else
                s = data:sub(pos)
                pos = #data + 1
            end
            return s
        elseif c == "n" then
            local s, e = data:find("^%s*[-+]?[%x%.xX]+[eEpP]?[-+]?%d*", pos)
            if not s then return nil end
            pos = e + 1
            return tonumber((data:sub(s, e):gsub("^%s+", "")))
        end
        error("bad argument to 'read' (invalid format)", 3)
    end
    function f:read(...)
        local n = select("#", ...)
        if n == 0 then return one("l") end
        local r = {}
        for i = 1, n do
            r[i] = one((select(i, ...)))
            if r[i] == nil then return table.unpack(r, 1, i) end
        end
        return table.unpack(r, 1, n)
    end
    function f:lines(...)
        local fmts = table.pack(...)
        return function() return f:read(table.unpack(fmts, 1, fmts.n)) end
    end
    function f:close()
        if closed then error("attempt to use a closed file", 2) end
        closed = true
        return status(code)
    end
    function f:seek(whence, off)
        whence, off = whence or "cur", off or 0
        local base = whence == "set" and 1 or whence == "end" and #data + 1 or pos
        pos = math.max(1, math.min(#data + 1, base + off))
        return pos - 1
    end
    function f:write() return nil, "Bad file descriptor" end
    function f:flush() return self end
    function f:setvbuf() return true end
    return setmetatable(f, {__name = "FILE*", __tostring = function() return closed and "file (closed)" or "file (popen)" end})
end

-- Файл для запису: зібране йде команді як stdin при close()
local function writer(cmd)
    local f, buf, closed = {}, {}, false
    function f:write(...)
        if closed then error("attempt to use a closed file", 2) end
        for i = 1, select("#", ...) do
            local v = select(i, ...)
            buf[#buf + 1] = type(v) == "number" and tostring(v) or v
        end
        return self
    end
    function f:close()
        if closed then error("attempt to use a closed file", 2) end
        closed = true
        local _, code = exec(cmd, table.concat(buf))
        return status(code)
    end
    function f:flush() return self end
    function f:setvbuf() return true end
    function f:read() return nil, "Bad file descriptor" end
    function f:lines() error("file not readable", 2) end
    function f:seek() return nil, "Illegal seek" end
    return setmetatable(f, {__name = "FILE*", __tostring = function() return closed and "file (closed)" or "file (popen)" end})
end

return function(cmd, mode)
    cmd, mode = tostring(cmd), mode or "r"
    if mode == "w" then return writer(cmd) end
    if mode ~= "r" then error("bad argument #2 to 'popen' (invalid mode)", 2) end
    local out, code = exec(cmd, nil, true)
    return reader(out, code)
end
)lua";

const char* const STREAM_FIELDS[] = {"stdout", "stderr", nullptr};
char POPEN_KEY; // реєстр: popen на Lua (створює перший виклик)

int loadStreams(lua_State* L) {
    if (luaL_loadbuffer(L, STREAMS, sizeof(STREAMS) - 1, "=stdio") != LUA_OK)
        return lua_error(L);
    lua_pushcfunction(L, l_writeFd);
    lua_call(L, 1, 1);
    return 1;
}

int loadPopen(lua_State* L) {
    if (luaL_loadbuffer(L, POPEN, sizeof(POPEN) - 1, "=popen") != LUA_OK)
        return lua_error(L);
    lua_pushcfunction(L, l_exec);
    lua_call(L, 1, 1);
    return 1;
}

int l_popen(lua_State* L) {
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, &POPEN_KEY) != LUA_TFUNCTION) {
        lua_pop(L, 1);
        lua_pushcfunction(L, loadPopen);
        lazyCall(L, 0, 1);
        lua_pushvalue(L, -1);
        lua_rawsetp(L, LUA_REGISTRYINDEX, &POPEN_KEY);
    }
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

int l_execute(lua_State* L) {
    lua_settop(L, 1);
    if (lua_isnil(L, 1)) { // оболонка є
        lua_pushboolean(L, 1);
        return 1;
    }
    luaL_tolstring(L, 1, nullptr);
    lua_replace(L, 1);
    l_exec(L);
    const lua_Integer code = lua_tointeger(L, -1);
    if (code == 0)
        lua_pushboolean(L, 1);
    else
        lua_pushnil(L);
    lua_pushliteral(L, "exit");
    lua_pushinteger(L, code);
    return 3;
}

} // namespace

void openProcIo(lua_State* L) {
    lua_getglobal(L, "os");
    lua_pushcfunction(L, l_execute);
    lua_setfield(L, -2, "execute");
    lua_getglobal(L, "io");
    lua_pushcfunction(L, l_popen);
    lua_setfield(L, -2, "popen");
    for (const char* const* n = STREAM_FIELDS; *n; n++) { // стандартні — у Serial, не в термінал скрипта
        lua_pushnil(L);
        lua_setfield(L, -2, *n);
    }
    lazyFields(L, STREAM_FIELDS, loadStreams);
    lua_pop(L, 2);
}

} // namespace luart
