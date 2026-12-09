#include "about.h"

#include <stdio.h>

#include <string>

#include "system/appmanager.h"
#include "system/menuapp.h"
#include "system/screen.h"
#include "system/version.h"

namespace {

std::string mb(uint32_t bytes) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%u MB", unsigned(bytes / (1024 * 1024)));
    return buf;
}

std::string compiler() {
    char buf[32];
#if defined(__clang__)
    snprintf(buf, sizeof(buf), "Clang %d.%d", __clang_major__, __clang_minor__);
#elif defined(__GNUC__)
    snprintf(buf, sizeof(buf), "GCC %d.%d", __GNUC__, __GNUC_MINOR__);
#elif defined(_MSC_VER)
    snprintf(buf, sizeof(buf), "MSVC %d", _MSC_VER);
#else
    snprintf(buf, sizeof(buf), "unknown compiler");
#endif
    return buf;
}

ui::App* makeProgram() {
    auto* app = new ui::MenuApp("Program");
    char buf[48];
    app->add(LV_SYMBOL_HOME, NILKA_OS_NAME " " NILKA_OS_VERSION);
    app->add(LV_SYMBOL_DOWNLOAD, "Built " __DATE__);
    snprintf(buf, sizeof(buf), "LVGL %d.%d.%d", LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
    app->add(LV_SYMBOL_IMAGE, buf);
    app->add(LV_SYMBOL_SETTINGS, compiler());
    const uint32_t s = nilka::os::millis() / 1000;
    snprintf(buf, sizeof(buf), "Up %uh %02um %02us", unsigned(s / 3600), unsigned(s / 60 % 60), unsigned(s % 60));
    app->add(LV_SYMBOL_REFRESH, buf);
    return app;
}

ui::App* makeBoard() {
    const nilka::sys::Info i = nilka::sys::info();
    const ui::Screen& scr = ui::screen();
    auto* app = new ui::MenuApp("Board");
    char buf[48];
    app->add(LV_SYMBOL_HOME, i.board);
    app->add(LV_SYMBOL_CHARGE, i.chip);
    if (i.cpuMhz)
        snprintf(buf, sizeof(buf), "%d cores, %d MHz", i.cores, i.cpuMhz);
    else
        snprintf(buf, sizeof(buf), "%d cores", i.cores);
    app->add(LV_SYMBOL_SETTINGS, buf);
    if (i.flash)
        app->add(LV_SYMBOL_DRIVE, "Flash " + mb(i.flash));
    if (i.psram) {
        snprintf(buf, sizeof(buf), "PSRAM %s, %u KB free", mb(i.psram).c_str(), unsigned(i.freePsram / 1024));
        app->add(LV_SYMBOL_DRIVE, buf);
    }
    if (i.freeHeap) {
        snprintf(buf, sizeof(buf), "RAM %u KB free", unsigned(i.freeHeap / 1024)); // внутрішня
        app->add(LV_SYMBOL_LIST, buf);
    }
    snprintf(buf, sizeof(buf), "%dx%d%s", int(scr.w), int(scr.h), scr.round ? " round" : "");
    app->add(LV_SYMBOL_IMAGE, buf);
    std::string in;
    if (scr.has(nilka::CapTouch))
        in += "touch";
    if (scr.has(nilka::CapEncoder))
        in += in.empty() ? "encoder" : " + encoder";
    if (scr.has(nilka::CapKeys))
        in += in.empty() ? "keys" : " + keys";
    app->add(LV_SYMBOL_KEYBOARD, in);
    if (!i.mac.empty())
        app->add(LV_SYMBOL_WIFI, i.mac);
    app->add(LV_SYMBOL_REFRESH, std::string("Reset: ") + i.resetReason);
    return app;
}

} // namespace

ui::App* makeAboutApp() {
    auto* app = new ui::MenuApp("About");
    // Сторінки створюються при відкритті — аптайм і вільна пам'ять актуальні
    app->add(LV_SYMBOL_HOME, "Program", [] {
        ui::AppManager::open(makeProgram());
    });
    app->add(LV_SYMBOL_SETTINGS, "Board", [] {
        ui::AppManager::open(makeBoard());
    });
    return app;
}
