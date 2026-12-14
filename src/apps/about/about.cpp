#include "about.h"

#include <stdio.h>

#include <string>

#include "system/appmanager.h"
#include "system/menuapp.h"
#include "system/screen.h"
#include "system/version.h"
#include "system/i18n.h"

#include <nilka.h>

namespace {

std::string mb(uint32_t bytes) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%u MB", unsigned(bytes / (1024 * 1024)));
    return buf;
}

ui::App* makeProgram() {
    auto* app = new ui::MenuApp(ui::tr("Program"));
    char buf[48];
    app->add(LV_SYMBOL_HOME, std::string(NILKA_OS_NAME) + "\t" + nilkaVersion()); // назва й версія — одним рядком (влазить на круглому)
    snprintf(buf, sizeof(buf), "LVGL\t%d.%d.%d", LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
    app->add(LV_SYMBOL_IMAGE, buf);
    std::string cc = nilkaCompiler(); // "GCC 15.2" -> назва ліворуч, версія праворуч
    const size_t sp = cc.find(' ');
    if (sp != std::string::npos)
        cc[sp] = '\t';
    app->add(LV_SYMBOL_SETTINGS, cc);
    return app;
}

ui::App* makeBoard() {
    const nilka::sys::Info i = nilka::sys::info();
    const ui::Screen& scr = ui::screen();
    auto* app = new ui::MenuApp(ui::tr("Board"));
    char buf[48];
    app->add(LV_SYMBOL_HOME, i.board);
    app->add(LV_SYMBOL_CHARGE, i.chip);
    if (i.cpuMhz)
        snprintf(buf, sizeof(buf), "CPU\t%d \xC3\x97 %d %s", i.cores, i.cpuMhz, ui::tr("MHz")); // 2 × 240 MHz
    else {
        char c[24];
        snprintf(c, sizeof(c), ui::tr("%d cores"), i.cores);
        snprintf(buf, sizeof(buf), "CPU\t%s", c);
    }
    app->add(LV_SYMBOL_SETTINGS, buf);
    if (i.flash)
        app->add(LV_SYMBOL_DRIVE, "Flash\t" + mb(i.flash));
    if (i.psram)
        app->add(LV_SYMBOL_DRIVE, "PSRAM\t" + mb(i.psram));
    if (const uint32_t ram = nilka::sys::totalHeap()) {
        snprintf(buf, sizeof(buf), "RAM\t%u KB", unsigned(ram / 1024)); // внутрішня, уся купа
        app->add(LV_SYMBOL_LIST, buf);
    }
    snprintf(buf, sizeof(buf), "%dx%d%s", int(scr.w), int(scr.h), scr.round ? ui::tr(" round") : "");
    app->add(LV_SYMBOL_IMAGE, buf);
    // Ввід — кожен окремим пунктом (разом «сенсор + енкодер» на круглому не влазить)
    if (scr.has(nilka::CapTouch))
        app->add(LV_SYMBOL_KEYBOARD, ui::tr("touch"));
    if (scr.has(nilka::CapEncoder))
        app->add(LV_SYMBOL_REFRESH, ui::tr("encoder"));
    if (scr.has(nilka::CapKeys))
        app->add(LV_SYMBOL_KEYBOARD, ui::tr("keys"));
    if (!i.mac.empty())
        app->add(LV_SYMBOL_WIFI, i.mac);
    // app->add(LV_SYMBOL_REFRESH, std::string("Reset\t") + i.resetReason);
    return app;
}

} // namespace

ui::App* makeAboutApp() {
    auto* app = new ui::MenuApp(ui::tr("About"));
    // Сторінки створюються при відкритті
    app->add(LV_SYMBOL_HOME, ui::tr("Program"), [] {
        ui::AppManager::open(makeProgram());
    });
    app->add(LV_SYMBOL_SETTINGS, ui::tr("Board"), [] {
        ui::AppManager::open(makeBoard());
    });
    return app;
}
