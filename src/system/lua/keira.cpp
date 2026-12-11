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
#include <lua.hpp>
#include <nilka.h>

#include "runtime.h"

namespace luart {

namespace {

const char KEIRA[] = R"lua(
lilka = nilka

local d = display
d.color565 = function(r, g, b) return d.rgb(math.floor(r), math.floor(g), math.floor(b)) end
d.fill_screen = function(c) d.clear(c) end
d.queue_draw = function() d.render() end
d.draw_pixel = d.pixel
d.draw_line = d.line
d.draw_rect = d.rect
d.draw_circle = d.circle
d.draw_image = d.image
d.draw_image_transformed = d.image
d.draw_arc = function(x, y, r1, r2, a1, a2, c) d.arc(x, y, r2, a1, a2, c, math.max(1, r2 - r1)) end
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
      d.text(line, cur.x, cur.y - math.floor(size * 0.8), cur.color, size)
      cur.x = cur.x + (d.text_size(line, size))
    end
  end
end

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

console = {print = function(...) sys.log(...) end}

util = {
  time = function() return sys.millis() / 1000 end,
  sleep = function(s) sys.sleep(math.floor(s * 1000)) end,
  exit = function() os.exit() end,
  free_ram = function() return sys.info().heap_free end,
  total_ram = function() return sys.info().heap_total end,
}

local m = math
m.clamp = m.clamp or function(v, lo, hi) return v < lo and lo or (v > hi and hi or v) end
m.lerp = m.lerp or function(a, b, t) return a + (b - a) * t end
m.map = m.map or function(v, a1, b1, a2, b2) return a2 + (v - a1) * (b2 - a2) / (b1 - a1) end
m.sign = m.sign or function(v) return v > 0 and 1 or (v < 0 and -1 or 0) end
m.round = m.round or function(v) return m.floor(v + 0.5) end
m.len = m.len or function(x, y) return m.sqrt(x * x + y * y) end
m.dist = m.dist or function(x1, y1, x2, y2) return m.sqrt((x2 - x1) ^ 2 + (y2 - y1) ^ 2) end
m.norm = m.norm or function(x, y)
  local l = m.sqrt(x * x + y * y)
  if l == 0 then return 0, 0 end
  return x / l, y / l
end
m.rotate = m.rotate or function(x, y, deg)
  local r = m.rad(deg)
  local c, s = m.cos(r), m.sin(r)
  return x * c - y * s, x * s + y * c
end
m.sum = m.sum or function(t) local s = 0 for _, v in ipairs(t) do s = s + v end return s end
m.avg = m.avg or function(t) return #t > 0 and m.sum(t) / #t or 0 end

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

} // namespace

bool openKeira(lua_State* L) {
    if (luaL_loadbuffer(L, KEIRA, sizeof(KEIRA) - 1, "=keira") != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
        nilka::os::log("[lua] keira: %s\n", lua_tostring(L, -1));
        lua_pop(L, 1);
        return false;
    }
    return true;
}

} // namespace luart
