#include "statusbarconfig.h"

#include <string>

#include "system/statusbar.h"
#include "system/i18n.h"

#include <nilka.h>

namespace sb = ui::statusbar;

namespace {
const char* ICONS[sb::WidgetCount] = {LV_SYMBOL_SD_CARD, LV_SYMBOL_REFRESH, LV_SYMBOL_BELL, LV_SYMBOL_WIFI, LV_SYMBOL_BLUETOOTH, LV_SYMBOL_BATTERY_3};
// По колу: off -> value -> icon (у віджетів лише з off/on — off -> on)
sb::Mode nextMode(sb::Widget w, sb::Mode m) {
    if (sb::modeCount(w) < 3)
        return m == sb::Mode::Off ? sb::Mode::Icon : sb::Mode::Off;
    switch (m) {
        case sb::Mode::Off:
            return sb::Mode::Value;
        case sb::Mode::Value:
            return sb::Mode::Icon;
        default:
            return sb::Mode::Off;
    }
}
} // namespace

void StatusBarConfigApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(ui::tr("Status bar"));
    menu->setBack([this] {
        close();
    });
    // Тап — наступний режим віджета по колу (місця віджетів фіксовані); віджети, яких на платі немає, — пропускаємо
    for (int w = 0; w < sb::WidgetCount; w++) {
        if (!sb::supported(sb::Widget(w)))
            continue;
        menu->add(ICONS[w], "", [this, w] {
            sb::Config c = sb::config();
            c.modes[w] = nextMode(sb::Widget(w), c.modes[w]);
            sb::setConfig(c);
            refresh();
        });
        // PSRAM — одразу під пам'яттю: показувати чи ні (вигляд — як у пам'яті)
        if (w == sb::Memory && nilka::sys::totalPsram() > 0) {
            menu->add(LV_SYMBOL_DRIVE, "", [this] {
                sb::Config c = sb::config();
                c.psram = !c.psram;
                sb::setConfig(c);
                refresh();
            });
        }
    }
    refresh();
}

void StatusBarConfigApp::refresh() {
    const sb::Config c = sb::config();
    for (int w = 0, i = 0; w < sb::WidgetCount; w++) {
        if (!sb::supported(sb::Widget(w)))
            continue;
        const std::string text = ui::trPair(sb::widgetName(sb::Widget(w)), sb::modeName(sb::Widget(w), c.modes[w]));
        menu->setText(i++, text.c_str());
        if (w == sb::Memory && nilka::sys::totalPsram() > 0)
            menu->setText(i++, ui::trPair("PSRAM", c.psram ? "on" : "off").c_str());
    }
}
