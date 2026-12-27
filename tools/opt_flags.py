# Гарячі бібліотеки — з -O2 (ядро ESP збирає все з -Os і -fno-jump-tables: таблиці переходів у flash небезпечні
# для коду в IRAM, коли кеш вимкнено; ці бібліотеки виконуються з flash, тож їм це не потрібно).
#  - Lua (mischief/lua): великий switch за опкодами в luaV_execute без таблиці переходів стає ланцюжком порівнянь
#    на кожну інструкцію.
#  - LVGL: рендер (draw/sw — заливки, змішування, зображення, текст), refr, area — працює на кожен кадр.
#
# Виклики назад у наш C++ ідуть через nilka_guard_* (src/system/guard.cpp): std::bad_alloc не має летіти крізь функції C.
# Файли бібліотек не змінюємо: збираємо їхні копії з .pio/build/<env>/guarded. Lua — ще й з -fexceptions: брак пам'яті поза
# lua_pcall кидає виняток з lua_atpanic (runtime.cpp).
import os

Import("env")

O2_FLAGS = ["-O2", "-fjump-tables", "-ftree-switch-conversion"]

# файл -> (оголошення, [(було, стало, скільки разів)])
GUARDS = {
    # NILKA_LITE: код і номери рядків скриптів /rom лишаються у flash (формат — tools/romfs.py). Звільнення такого вказівника
    # пропускає Pool (src/system/lua/pool.h), а GCdebt тут — щоб лік пам'яті зійшовся, коли функцію приберуть
    "/lua/src/lundump.c": ("int nilka_in_flash(const void * p);", [
        ("static l_noret error (LoadState *S, const char *why) {",
         "static const void *inPlace (LoadState *S, size_t size, size_t align) {\n"
         "  const char *p;\n"
         "  while ((size_t)S->Z->p & (align - 1)) { S->Z->p++; S->Z->n--; }\n"
         "  p = S->Z->p; S->Z->p += size; S->Z->n -= size;\n"
         "  G(S->L)->GCdebt += (l_mem)size;\n"
         "  return p;\n"
         "}\n"
         "static l_noret error (LoadState *S, const char *why) {", 1),
        ("  f->code = luaM_newvectorchecked(S->L, n, Instruction);",
         "  if (nilka_in_flash(S->Z->p)) {\n"
         "    f->code = (Instruction *)inPlace(S, n * sizeof(Instruction), 4);\n"
         "    f->sizecode = n;\n"
         "    return;\n"
         "  }\n"
         "  f->code = luaM_newvectorchecked(S->L, n, Instruction);", 1),
        ("  f->lineinfo = luaM_newvectorchecked(S->L, n, ls_byte);",
         "  if (nilka_in_flash(S->Z->p)) {\n"
         "    f->lineinfo = (ls_byte *)inPlace(S, n, 1);\n"
         "    f->sizelineinfo = n;\n"
         "    n = loadInt(S);\n"
         "    f->abslineinfo = (AbsLineInfo *)inPlace(S, n * sizeof(AbsLineInfo), 4);\n"
         "    f->sizeabslineinfo = n;\n"
         "    loadInt(S); loadInt(S);\n"
         "    return;\n"
         "  }\n"
         "  f->lineinfo = luaM_newvectorchecked(S->L, n, ls_byte);", 1)]),
    "/lua/src/ldo.c": ("struct lua_State; int nilka_guard_lua(int (*f)(struct lua_State*), struct lua_State* L);", [
        ("n = (*f)(L);", "n = nilka_guard_lua(f, L);", 1)]),
    "/lvgl/src/misc/lv_event.c": ("#include <lvgl.h>\nvoid nilka_guard_event(lv_event_cb_t cb, lv_event_t * e);", [
        ("dsc->cb(e);", "nilka_guard_event(dsc->cb, e);", 1)]),
    "/lvgl/src/misc/lv_timer.c": ("#include <lvgl.h>\nvoid nilka_guard_timer(lv_timer_cb_t cb, lv_timer_t * t);", [
        ("timer->timer_cb(timer);", "nilka_guard_timer(timer->timer_cb, timer);", 1)]),
    "/lvgl/src/misc/lv_async.c": ("void nilka_guard_call(void (*cb)(void *), void * arg);", [
        ("info_save.cb(info_save.user_data);", "nilka_guard_call(info_save.cb, info_save.user_data);", 1)]),
    "/lvgl/src/misc/lv_anim.c": ("#include <lvgl.h>\nvoid nilka_guard_anim(void (*cb)(void *, int32_t), void * var, int32_t v);\n"
                                 "void nilka_guard_call(void (*cb)(void *), void * arg);", [
        ("a->exec_cb(a->var, new_value);", "nilka_guard_anim(a->exec_cb, a->var, new_value);", 1),
        ("new_anim->exec_cb(new_anim->var, new_anim->current_value);",
         "nilka_guard_anim(new_anim->exec_cb, new_anim->var, new_anim->current_value);", 1),
        ("a->completed_cb(a);", "nilka_guard_call((void (*)(void *))a->completed_cb, a);", 1)]),
}


def guarded(path):
    """Шлях до копії з захищеними викликами; None — файл не з переліку."""
    for tail, (decl, changes) in GUARDS.items():
        if not path.endswith(tail) and not path.endswith(tail.replace("/src/", "/")):
            continue
        with open(path, encoding="utf-8", newline="") as f:
            text = f.read()
        for old, new, count in changes:
            if text.count(old) != count:
                print(f"opt_flags.py: у {path} немає очікуваного виклику {old!r} — бібліотека змінилась")
                env.Exit(1)
            text = text.replace(old, new)
        out = os.path.join(env.subst("$BUILD_DIR"), "guarded", os.path.basename(path))
        text = f'{decl}\n#line 1 "{path}"\n{text}'
        if not os.path.exists(out) or open(out, encoding="utf-8", newline="").read() != text:
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with open(out, "w", encoding="utf-8", newline="") as f:
                f.write(text)
        return out
    return None


def opt(env, node):
    path = node.get_abspath().replace("\\", "/")
    # Бібліотеки компілюються з копій у .pio/build/<env>/libXXX/{lua,lvgl}/ (свої .cpp у src/system/lua — не *.c)
    if "/lua/" in path or "/lvgl/" in path:
        flags = env["CCFLAGS"] + O2_FLAGS + (["-fexceptions"] if "/lua/" in path else [])
        source = node.srcnode().get_abspath().replace("\\", "/")
        copy = guarded(source)
        if copy:
            return env.Object(target=os.path.splitext(node.get_abspath())[0] + ".c.o", source=env.File(copy), CCFLAGS=flags,
                              CPPPATH=[os.path.dirname(source)] + list(env.get("CPPPATH", [])))
        return env.Object(node, CCFLAGS=flags)
    return node


env.AddBuildMiddleware(opt, "*.c")
