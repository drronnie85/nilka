// Сумісність із Lua API KeiraOS (Лілка): власна реалізація тих самих імен поверх модулів nilka, щоб ігри для
// Keira запускались без переписування. Лише те, що має сенс на nilka:
//   lilka            — та сама таблиця, що nilka (lilka.update(delta) / lilka.draw(), show_fps ігнорується)
//   display          — color565, fill_screen, queue_draw, draw_pixel/line/rect/circle/image, fill_rect/circle,
//                      set_cursor, set_font, set_text_color, set_text_size, print (курсор: y — базова лінія)
//   resources        — load_image(path [, transparent]), rotate_image(img, deg, blank), delete(img),
//                      read_file/write_file; load_audio(path) -> audio.load (лише WAV; mp3 -> nil)
//   util             — time() (секунди), sleep(s), exit(), free_ram(), total_ram()
//   math             — clamp, lerp, map, sign, round, norm, len, dist, rotate (градуси, за годинниковою), sum, avg
//   buzzer           — той самий, що в nilka (play, play_melody, stop), notes.*
//   console          — print(...) -> системний лог (sys.log)
//   serial, http     — comm.cpp (ті самі імена й поведінка, що в Keira)
//   audio            — nilka audio + play(sound) / stop() / set_volume(0..1) / get_volume / is_playing / pause / resume
// Кольори — 0xRRGGBB, як у nilka (color565 повертає той самий формат).
#include <cmath>

#include <lua.hpp>
#include <nilka.h>

#include "runtime.h"

namespace luart {

namespace {

const char KEIRA_DISPLAY_LUA[] = R"lua(
-- Під час створення нічого зі скрипта не викликати: display він уже міг змінити (rawget; див. lazy.cpp)
local d = {}
d.color565 = function(r, g, b) return display.rgb(math.floor(r), math.floor(g), math.floor(b)) end
d.fill_screen = function(c) display.clear(c) end
d.queue_draw = function() display.render() end
d.draw_pixel = rawget(display, "pixel")
d.draw_line = rawget(display, "line")
d.draw_rect = rawget(display, "rect")
d.draw_circle = rawget(display, "circle")
d.draw_image = rawget(display, "image")
d.draw_image_transformed = rawget(display, "image")
d.draw_arc = function(x, y, r1, r2, a1, a2, c) display.arc(x, y, r2, a1, a2, c, math.max(1, r2 - r1)) end
d.fill_arc = d.draw_arc

-- Текст із курсором (Adafruit GFX): y — базова лінія; шрифти Keira -> найближчий наш розмір
local cur = {x = 0, y = 0, color = 0xFFFFFF, size = 20, scale = 1} -- у Keira за замовчуванням 10x20
local FONTS = {["10x20"] = 20, ["9x18"] = 20, ["9x15"] = 14, ["8x13"] = 14, ["7x13"] = 14, ["6x13"] = 14,
               ["6x12"] = 14, ["5x8"] = 14, ["5x7"] = 14, ["4x6"] = 14}
d.set_cursor = function(x, y) cur.x, cur.y = x, y end
d.set_font = function(name) cur.size = FONTS[name] or 14 end
d.set_text_color = function(c) cur.color = c end
d.set_text_size = function(s) cur.scale = math.max(1, math.floor(s)) end
d.set_text_bound = function() end
d.print = function(...)
  local parts = {}
  for i = 1, select("#", ...) do parts[#parts + 1] = tostring((select(i, ...))) end
  local s = table.concat(parts)
  local size = cur.size * cur.scale
  local first = true
  for line in (s .. "\n"):gmatch("(.-)\n") do
    if not first then
      cur.x = 0
      cur.y = cur.y + size + 2
    end
    first = false
    if #line > 0 then
      display.text(line, cur.x, cur.y - math.floor(size * 0.8), cur.color, size)
      cur.x = cur.x + (display.text_size(line, size))
    end
  end
end

return d
)lua";

const char RESOURCES[] = R"lua(
resources = {
  load_image = function(path, transparent) return image.load(path, transparent) end,
  rotate_image = function(img, deg, blank) return image.rotate(img, deg, blank) end,
  delete = function(img) if img and img.free then img:free() end end,
  load_audio = function(p) return (audio.load(p)) end,
  read_file = function(path)
    local f = assert(io.open(path, "rb"))
    local s = f:read("a")
    f:close()
    return s
  end,
  write_file = function(path, s)
    local f = assert(io.open(path, "wb"))
    f:write(s)
    f:close()
  end,
}

)lua";

const char CONSOLE[] = R"lua(
console = {print = function(...) sys.log(...) end}
)lua";

const char UTIL[] = R"lua(
util = {
  time = function() return sys.millis() / 1000 end,
  sleep = function(s) sys.sleep(math.floor(s * 1000)) end,
  exit = function() os.exit() end,
  free_ram = function() return sys.info().heap_free end,
  total_ram = function() return sys.info().heap_total end,
}

)lua";

const char AUDIO[] = R"lua(
audio.set_volume = function(g) audio.volume(math.floor(g * 100 + 0.5)) end
audio.get_volume = function() return audio.volume() / 100 end
audio.is_playing = function() return audio.playing() end
-- Keira: pause()/resume() без аргументів (усе, що грає) — ігноруємо; з голосом — як у nilka
do
  local pause = audio.pause
  audio.pause = function(v, p) if v then pause(v, p) end end
  audio.resume = function(v) if v then pause(v, false) end end
end
)lua";

void run(lua_State* L, const char* code, size_t n, const char* name) {
    if (luaL_loadbuffer(L, code, n, name) != LUA_OK)
        lua_error(L);
    lua_call(L, 0, 0);
}

void openResources(lua_State* L) {
    run(L, RESOURCES, sizeof(RESOURCES) - 1, "=resources");
}

void openConsole(lua_State* L) {
    run(L, CONSOLE, sizeof(CONSOLE) - 1, "=console");
}

void openUtil(lua_State* L) {
    run(L, UTIL, sizeof(UTIL) - 1, "=util");
}

// math.* Keira — на C: у кожному стані, але без замикань. Арифметика — lua_arith (цілі лишаються цілими)
int m_clamp(lua_State* L) {
    luaL_checknumber(L, 1);
    luaL_checknumber(L, 2);
    luaL_checknumber(L, 3);
    lua_pushvalue(L, lua_compare(L, 1, 2, LUA_OPLT) ? 2 : lua_compare(L, 3, 1, LUA_OPLT) ? 3 : 1);
    return 1;
}

int m_lerp(lua_State* L) { // a + (b - a) * t
    for (int i = 1; i <= 3; i++)
        luaL_checknumber(L, i);
    lua_pushvalue(L, 1);
    lua_pushvalue(L, 2);
    lua_pushvalue(L, 1);
    lua_arith(L, LUA_OPSUB);
    lua_pushvalue(L, 3);
    lua_arith(L, LUA_OPMUL);
    lua_arith(L, LUA_OPADD);
    return 1;
}

int m_map(lua_State* L) { // a2 + (v - a1) * (b2 - a2) / (b1 - a1)
    for (int i = 1; i <= 5; i++)
        luaL_checknumber(L, i);
    lua_pushvalue(L, 4);
    lua_pushvalue(L, 1);
    lua_pushvalue(L, 2);
    lua_arith(L, LUA_OPSUB);
    lua_pushvalue(L, 5);
    lua_pushvalue(L, 4);
    lua_arith(L, LUA_OPSUB);
    lua_arith(L, LUA_OPMUL);
    lua_pushvalue(L, 3);
    lua_pushvalue(L, 2);
    lua_arith(L, LUA_OPSUB);
    lua_arith(L, LUA_OPDIV);
    lua_arith(L, LUA_OPADD);
    return 1;
}

int m_sign(lua_State* L) {
    const lua_Number v = luaL_checknumber(L, 1);
    lua_pushinteger(L, v > 0 ? 1 : v < 0 ? -1 : 0);
    return 1;
}

int m_round(lua_State* L) {
    const lua_Number v = std::floor(luaL_checknumber(L, 1) + lua_Number(0.5));
    lua_Integer i;
    if (lua_numbertointeger(v, &i))
        lua_pushinteger(L, i);
    else
        lua_pushnumber(L, v);
    return 1;
}

int m_len(lua_State* L) {
    const lua_Number x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2);
    lua_pushnumber(L, std::sqrt(x * x + y * y));
    return 1;
}

int m_dist(lua_State* L) {
    const lua_Number x = luaL_checknumber(L, 3) - luaL_checknumber(L, 1), y = luaL_checknumber(L, 4) - luaL_checknumber(L, 2);
    lua_pushnumber(L, std::sqrt(x * x + y * y));
    return 1;
}

int m_norm(lua_State* L) {
    const lua_Number x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2), l = std::sqrt(x * x + y * y);
    if (l == 0) {
        lua_pushinteger(L, 0);
        lua_pushinteger(L, 0);
    } else {
        lua_pushnumber(L, x / l);
        lua_pushnumber(L, y / l);
    }
    return 2;
}

int m_rotate(lua_State* L) {
    const lua_Number x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2);
    const lua_Number r = luaL_checknumber(L, 3) * lua_Number(3.14159265358979323846 / 180.0);
    const lua_Number c = std::cos(r), s = std::sin(r);
    lua_pushnumber(L, x * c - y * s);
    lua_pushnumber(L, x * s + y * c);
    return 2;
}

int m_sum(lua_State* L) {
    luaL_checkany(L, 1);
    lua_settop(L, 1);
    lua_pushinteger(L, 0);
    for (lua_Integer i = 1; lua_geti(L, 1, i) != LUA_TNIL; i++)
        lua_arith(L, LUA_OPADD);
    lua_pop(L, 1);
    return 1;
}

int m_avg(lua_State* L) {
    luaL_checkany(L, 1);
    const lua_Integer n = luaL_len(L, 1);
    if (n <= 0) {
        lua_pushinteger(L, 0);
        return 1;
    }
    m_sum(L);
    lua_pushinteger(L, n);
    lua_arith(L, LUA_OPDIV);
    return 1;
}

} // namespace

const char* const KEIRA_DISPLAY[] = {"color565", "fill_screen", "queue_draw", "draw_pixel", "draw_line", "draw_rect", "draw_circle",
                                     "draw_image", "draw_image_transformed", "draw_arc", "fill_arc", "set_cursor", "set_font",
                                     "set_text_color", "set_text_size", "set_text_bound", "print", nullptr};

int keiraDisplay(lua_State* L) {
    if (luaL_loadbuffer(L, KEIRA_DISPLAY_LUA, sizeof(KEIRA_DISPLAY_LUA) - 1, "=keira") != LUA_OK)
        return lua_error(L);
    lua_call(L, 0, 1);
    return 1;
}

void keiraAudio(lua_State* L) {
    run(L, AUDIO, sizeof(AUDIO) - 1, "=keira");
}

void openKeira(lua_State* L) {
    lua_getglobal(L, "nilka");
    lua_setglobal(L, "lilka");
    static const luaL_Reg fns[] = {
        {"clamp", m_clamp}, {"lerp", m_lerp}, {"map", m_map}, {"sign", m_sign}, {"round", m_round}, {"len", m_len},
        {"dist", m_dist}, {"norm", m_norm}, {"rotate", m_rotate}, {"sum", m_sum}, {"avg", m_avg}, {nullptr, nullptr},
    };
    lua_getglobal(L, "math");
    luaL_setfuncs(L, fns, 0);
    lua_pop(L, 1);
}

extern const Module KEIRA_MODULES[];
const Module KEIRA_MODULES[] = {
    {"resources", openResources},
    {"console", openConsole},
    {"util", openUtil},
    {nullptr, nullptr},
};

} // namespace luart
