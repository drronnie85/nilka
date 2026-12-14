# Гарячі бібліотеки — з -O2 (ядро ESP збирає все з -Os і -fno-jump-tables: таблиці переходів у flash небезпечні
# для коду в IRAM, коли кеш вимкнено; ці бібліотеки виконуються з flash, тож їм це не потрібно).
#  - Lua (mischief/lua): великий switch за опкодами в luaV_execute без таблиці переходів стає ланцюжком порівнянь
#    на кожну інструкцію.
#  - LVGL: рендер (draw/sw — заливки, змішування, зображення, текст), refr, area — працює на кожен кадр.
Import("env")

O2_FLAGS = ["-O2", "-fjump-tables", "-ftree-switch-conversion"]


def opt(env, node):
    path = node.get_abspath().replace("\\", "/")
    # Бібліотеки компілюються з копій у .pio/build/<env>/libXXX/{lua,lvgl}/ (свої .cpp у src/system/lua — не *.c)
    if "/lua/" in path or "/lvgl/" in path:
        return env.Object(node, CCFLAGS=env["CCFLAGS"] + O2_FLAGS)
    return node


env.AddBuildMiddleware(opt, "*.c")
