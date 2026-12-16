#include "usbdriveapp.h"

#include <string.h>

#include <nilka.h>

#include "system/notify.h"
#include "system/ui.h"
#include "system/i18n.h"
#include "system/theme.h"

namespace usb = nilka::usbdrive;

namespace {
constexpr uint32_t WRITE_QUIET_MS = 1500; // ПК писав нещодавно — вихід може зіпсувати файли
} // namespace

void UsbDriveApp::onCreate() {
    lv_obj_t* c = content();
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(c, 8, 0);

    lv_obj_t* icon = lv_label_create(c);
    lv_label_set_text(icon, LV_SYMBOL_USB);
    lv_obj_set_style_text_font(icon, ui::theme::font(48), 0);
    lv_obj_set_style_text_color(icon, lv_theme_get_color_primary(c), 0);

    status = lv_label_create(c);
    lv_label_set_text(status, ui::tr("Starting..."));
    lv_obj_set_style_text_font(status, ui::theme::font(20), 0);

    hint = lv_label_create(c);
    lv_label_set_text(hint, "");
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(hint, lv_pct(100));
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x8C96A0), 0);

    timer = lv_timer_create(
        [](lv_timer_t* t) {
            static_cast<UsbDriveApp*>(lv_timer_get_user_data(t))->refresh();
        },
        250,
        this
    );
}

void UsbDriveApp::onShow() {
    if (started)
        return;
    started = true;
    // Після анімації відкриття: далі /sd недоступна, звук із картки — зупинити
    ui::post([this] {
        nilka::audio::stopAll();
        usb::start();
        refresh();
    });
}

void UsbDriveApp::onDestroy() {
    if (timer)
        lv_timer_delete(timer);
    timer = nullptr;
}

void UsbDriveApp::refresh() {
    const usb::State st = usb::state();
    const char* s = "Starting...";
    const char* h = "";
    switch (st) {
        case usb::State::Off:
            break;
        case usb::State::Waiting:
            s = "Connect to PC";
            h = "SD card will appear as a USB drive.\nBack - finish (restart)";
            break;
        case usb::State::Connected:
            s = nilka::os::millis() - usb::lastActivity() < WRITE_QUIET_MS ? "Working..." : "Connected";
            h = "Eject the drive on the PC,\nthen press Back (restart)";
            break;
        case usb::State::Ejected:
            s = "Ejected";
            h = "Restarting...";
            if (!ejectedAt)
                ejectedAt = nilka::os::millis();
            else if (nilka::os::millis() - ejectedAt > 1000)
                usb::stop();
            break;
        case usb::State::Failed:
            s = "No SD card";
            h = "Insert a card and try again";
            break;
    }
    s = ui::tr(s);
    h = ui::tr(h);
    if (strcmp(lv_label_get_text(status), s) != 0)
        lv_label_set_text(status, s);
    if (strcmp(lv_label_get_text(hint), h) != 0)
        lv_label_set_text(hint, h);
}

bool UsbDriveApp::onEvent(const nilka::Event& e) {
    if (e.action != nilka::Action::Back)
        return false;
    const usb::State st = usb::state();
    if (st == usb::State::Failed || st == usb::State::Off)
        return false; // звичайне закриття — USB не вмикався
    if (st == usb::State::Connected && nilka::os::millis() - usb::lastActivity() < WRITE_QUIET_MS) {
        ui::notify(ui::tr("PC is using the drive - wait"), 1500);
        return true;
    }
    usb::stop(); // назад до COM-порту і /sd — лише перезапуском
    return true;
}
