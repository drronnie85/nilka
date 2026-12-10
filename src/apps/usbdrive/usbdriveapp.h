#pragma once
// SD-картка як USB-флешка для ПК. Відкриття вмикає режим (COM-порт зникає), вихід — Back або «безпечно витягти» на ПК,
// після чого пристрій перезапускається.
#include "system/app.h"

class UsbDriveApp : public ui::App {
public:
    UsbDriveApp() : App("usbdrive") {
    }

protected:
    void onCreate() override;
    void onShow() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void refresh();

    lv_obj_t* status = nullptr;
    lv_obj_t* hint = nullptr;
    lv_timer_t* timer = nullptr;
    bool started = false;
    uint32_t ejectedAt = 0;
};
