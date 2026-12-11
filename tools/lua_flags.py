# Інтерпретатор Lua (бібліотека mischief/lua) — з -O2 і таблицями переходів.
# Ядро ESP збирає все з -Os і -fno-jump-tables (таблиці переходів у flash небезпечні для коду в IRAM,
# коли кеш вимкнено). Lua виконується з flash, тож для неї це не потрібно, а великий switch за опкодами
# в luaV_execute без таблиці переходів стає ланцюжком порівнянь на кожну інструкцію.
Import("env")

LUA_FLAGS = ["-O2", "-fjump-tables", "-ftree-switch-conversion"]


def lua_opt(env, node):
    path = node.get_abspath().replace("\\", "/")
    # Бібліотека компілюється з копії в .pio/build/<env>/libXXX/lua/ (свої .cpp у src/system/lua — не *.c)
    if "/lua/" in path:
        return env.Object(node, CCFLAGS=env["CCFLAGS"] + LUA_FLAGS)
    return node


env.AddBuildMiddleware(lua_opt, "*.c")
