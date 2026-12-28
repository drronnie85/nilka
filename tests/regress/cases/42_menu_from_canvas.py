"""Меню, відкрите з полотна кнопкою «праворуч»: сама ця кнопка меню вже не гортає."""
import time

BOARDS = ("lilka", "cardputer")


def run(t):
    t.write("/home/nilka/m.lua", """nilka.need_gui()
nilka.fps = 20
function nilka.update()
  if controller.get_state().right.just_pressed then
    local m = ui.Menu("T")
    for i = 1, 9 do m:add(nil, "item " .. i) end
    m:show()
  end
end
function nilka.draw() display.clear(0) end""")
    t.lua('ui.launch("/home/nilka/m.lua")')
    time.sleep(1.5)
    t.key("right")
    t.see("item 1")
    time.sleep(0.6)
    t.check("item 1" in t.selected(), f"вибрано перший: {t.selected()!r}")
