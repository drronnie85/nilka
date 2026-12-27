/* nilka_luac СПИСОК — байткод скриптів /rom для збірки без PSRAM (tools/romfs.py). Рядок списку: файл, вихід, ім'я — через табуляцію.
   Та сама Lua, що й на пристрої (LUA_32BITS), тож формат збігається; збирає її sim/CMakeLists.txt. Помилка в скрипті — код 1. */
#include <stdio.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"

static int writer(lua_State* L, const void* p, size_t n, void* f) {
    (void)L;
    return n && fwrite(p, 1, n, (FILE*)f) != n;
}

int main(int argc, char** argv) {
    char line[4096], chunk[1100];
    int bad = 0;
    FILE* list = argc == 2 ? fopen(argv[1], "rb") : NULL;
    if (!list) {
        fprintf(stderr, "usage: nilka_luac LIST\n");
        return 2;
    }
    while (fgets(line, sizeof(line), list)) {
        char *in, *out, *name;
        lua_State* L;
        FILE* f;
        line[strcspn(line, "\r\n")] = 0;
        in = strtok(line, "\t");
        out = strtok(NULL, "\t");
        name = strtok(NULL, "\t");
        if (!name)
            continue;
        L = luaL_newstate();
        snprintf(chunk, sizeof(chunk), "@%s", name);
        {
            /* текст — самі: luaL_loadfilex дав би чанку ім'я файлу на ПК */
            luaL_Buffer b;
            size_t n;
            const char* s;
            f = fopen(in, "rb");
            luaL_buffinit(L, &b);
            while (f && (n = fread(luaL_prepbuffer(&b), 1, LUAL_BUFFERSIZE, f)) > 0)
                luaL_addsize(&b, n);
            if (f)
                fclose(f);
            luaL_pushresult(&b);
            s = lua_tolstring(L, -1, &n);
            if (!f || luaL_loadbufferx(L, s, n, chunk, "t") != LUA_OK) {
                fprintf(stderr, "%s: %s\n", in, f ? lua_tostring(L, -1) : "can't open");
                bad = 1;
                lua_close(L);
                continue;
            }
        }
        f = fopen(out, "wb");
        if (!f || lua_dump(L, writer, f, 0) != 0) {
            fprintf(stderr, "%s: can't write\n", out);
            bad = 1;
        }
        if (f && fclose(f) != 0)
            bad = 1;
        lua_close(L);
    }
    fclose(list);
    return bad;
}
