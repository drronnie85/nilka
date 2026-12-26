// Виклики назад з бібліотек на C. Виняток std::bad_alloc крізь їхні функції не проходить (немає таблиць розкрутки) або лишив би
// їхній стан наполовину зміненим, тому ловимо його одразу на межі. tools/opt_flags.py підставляє ці функції в ldo.c, lv_event.c,
// lv_timer.c, lv_async.c і lv_anim.c (лише ESP; у симуляторі пам'ять не закінчується).
#ifndef NILKA_SIM
#include <nilka.h>
#include <oom.h>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
}
#include <lvgl.h>

extern "C" {

// Функція Lua на C++: брак пам'яті — звичайна помилка Lua, її бачить pcall скрипта
int nilka_guard_lua(lua_CFunction f, lua_State* L) {
    int n = 0;
    bool oom = false;
    try {
        n = f(L);
    } catch (const std::bad_alloc&) {
        oom = true;
    } catch (const std::system_error&) {
        oom = true;
    }
    if (!oom)
        return n;
    nilka::os::outOfMemory("lua"); // поза catch: luaL_error — longjmp, об'єкт винятку інакше лишився б
    return luaL_error(L, "not enough memory");
}

void nilka_guard_event(lv_event_cb_t cb, lv_event_t* e) {
    nilka::os::survive("ui event", [&] { cb(e); });
}

void nilka_guard_timer(lv_timer_cb_t cb, lv_timer_t* t) {
    nilka::os::survive("ui timer", [&] { cb(t); });
}

void nilka_guard_call(void (*cb)(void*), void* arg) {
    nilka::os::survive("ui call", [&] { cb(arg); });
}

void nilka_guard_anim(void (*cb)(void*, int32_t), void* var, int32_t v) {
    nilka::os::survive("ui animation", [&] { cb(var, v); });
}

} // extern "C"
#endif
