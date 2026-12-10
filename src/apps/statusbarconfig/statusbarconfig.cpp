#include "statusbarconfig.h"

#include <string>

#include "system/statusbar.h"

namespace sb = ui::statusbar;

namespace {
const char* ICONS[sb::WidgetCount] = {LV_SYMBOL_SD_CARD, LV_SYMBOL_REFRESH, LV_SYMBOL_BELL, LV_SYMBOL_WIFI, LV_SYMBOL_BLUETOOTH, LV_SYMBOL_BATTERY_3};
} // namespace

void StatusBarConfigApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle("Status bar");
    menu->setBack([this] {
        close();
    });
    // Тап — наступний режим віджета по колу (місця віджетів фіксовані); віджети, яких на платі немає, — пропускаємо
    for (int w = 0; w < sb::WidgetCount; w++) {
        if (!sb::supported(sb::Widget(w)))
            continue;
        menu->add(ICONS[w], "", [this, w] {
            sb::Config c = sb::config();
            c.modes[w] = sb::Mode((int(c.modes[w]) + 1) % sb::modeCount(sb::Widget(w)));
            sb::setConfig(c);
            refresh();
        });
    }
    refresh();
}

void StatusBarConfigApp::refresh() {
    const sb::Config c = sb::config();
    for (int w = 0, i = 0; w < sb::WidgetCount; w++) {
        if (!sb::supported(sb::Widget(w)))
            continue;
        const std::string text = std::string(sb::widgetName(sb::Widget(w))) + ": " + sb::modeName(sb::Widget(w), c.modes[w]);
        menu->setText(i++, text.c_str());
    }
}
