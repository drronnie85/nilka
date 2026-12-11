#pragma once
// Налаштування мережевого сервера (Telnet, FTP): увімкнути/вимкнути, пароль, стан (адреса / клієнт — лише коли увімкнено).
#include <memory>
#include <string>

#include "system/app.h"
#include "system/widgets/menu.h"

class ServerConfigApp : public ui::App {
public:
    // Функції сервісу (telnet::..., ftp::...)
    struct Server {
        const char* title;
        bool (*enabled)();
        void (*setEnabled)(bool);
        bool (*hasPassword)();
        std::string (*password)();
        void (*setPassword)(const std::string&);
        std::string (*status)();
    };

    explicit ServerConfigApp(const Server& s) : App("server"), srv(s) {
    }

    static ServerConfigApp* forTelnet();
    static ServerConfigApp* forFtp();
    static ServerConfigApp* forWeb();

protected:
    void onCreate() override;
    void onShow() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override; // довгий тап / Start на паролі — згенерувати новий

private:
    void refresh();

    const Server srv;
    std::unique_ptr<ui::Menu> menu;
    lv_timer_t* timer = nullptr;
};
