#pragma once
// Заставка (screensaver): після N хвилин без вводу — файл (Lua-скрипт, як шпалери, або картинка/GIF) на весь екран без
// меню й статусбару. Будь-який ввід закриває її і далі не йде. Показують шпалери (wallpaper::setOverride) під порожнім
// прозорим екраном. Не вмикається поверх повноекранних застосунків (ігри, відео, карта, клавіатура) і USB-накопичувача.
// Налаштування — особисті (users::prefString "screensaver"): "file" — шлях або "" (немає), "minutes" — 1..120.
// Вибір теми (theme::set) ставить її заставку (screensaver у theme.lua) або прибирає, як і шпалери.
#include <string>

namespace nilka {
struct Event;
}

namespace ui {
namespace screensaver {

constexpr int DEFAULT_MINUTES = 5;
constexpr int MAX_MINUTES = 120;

std::string file(); // "" — немає
int minutes();
void setFile(const std::string& f);
void setMinutes(int m);

void begin();                           // стежити за бездіяльністю (під ui::Lock)
bool onInput(const nilka::Event& e);    // з розбору вводу: true — подію з'їла заставка. Під ui::Lock
bool show();                            // зараз (перегляд у налаштуваннях); false — немає що. Під ui::Lock
bool active();

} // namespace screensaver
} // namespace ui
