#pragma once
// Налаштування WiFi: увімкнути/вимкнути, сканування, підключення (з паролем), інфо/забути мережу.
//   Activate на мережі — підключитись (збережена — одразу, захищена — спершу пароль)
//   Menu (довгий тап / Start) на мережі — деталі: підключитись/відключитись/забути
#include <memory>
#include <string>
#include <vector>

#include "system/app.h"
#include "system/widgets/menu.h"

class WiFiConfigApp : public ui::App {
public:
    WiFiConfigApp() : App("wifi") {
    }

protected:
    void onCreate() override;
    void onShow() override;
    void onDestroy() override;
    bool onEvent(const nilka::Event& e) override;

private:
    void rebuild(); // перебудувати меню зі списку мереж
    void refresh(); // оновити тексти/іконки без перебудови
    void startScan();
    void activateNetwork(int i);
    void showDetails(int i);
    static void onTimer(lv_timer_t* t);

    std::unique_ptr<ui::Menu> menu;
    std::vector<nilka::wifi::Network> networks;
    lv_timer_t* timer = nullptr;
    bool scanning = false;
    static constexpr int FIRST_NETWORK = 4; // 0 — вкл/викл, 1 — потужність, 2 — ім'я, 3 — сканувати
};
