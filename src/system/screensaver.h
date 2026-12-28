#pragma once
// Заставка (screensaver): після N хвилин без вводу — файл (Lua-скрипт, як шпалери, або картинка/GIF) на весь екран без
// меню й статусбару. Будь-який ввід закриває її і далі не йде. Показують шпалери (wallpaper::setOverride) під порожнім
// прозорим екраном. Не вмикається й не гасне, поки верхній застосунок просить (App::setKeepAwake, Lua screensaver.inhibit)
// або працює USB-накопичувач.
// Налаштування — особисті (users::prefString "screensaver"): "file" — шлях або "" (немає), "minutes" — 1..120.
// Вимкнення екрана: "off" — хвилини без вводу (0 — ніколи), відлік від останнього дотику, як і в заставки. Вмикає його
// ввід (теж далі не йде) або новий застосунок на екрані (тривога, діалог — AppManager::open); повідомлення — ні. Скрипт чи сервіс
// (тривога, таймер) будить сам — interrupt (Lua screensaver.wake).
// Вибір теми (theme::set) ставить її заставку (screensaver у theme.lua) або прибирає, як і шпалери.
#include <string>

namespace nilka {
struct Event;
}

namespace ui {
namespace screensaver {

constexpr int DEFAULT_MINUTES = 2;
constexpr int DEFAULT_OFF = 5;
constexpr int MAX_MINUTES = 120;

std::string file(); // "" — немає
int minutes();
void setFile(const std::string& f);
void setMinutes(int m);
int offMinutes(); // 0 — не вимикати
void setOffMinutes(int m);

bool wakeOnMotion(); // «Будити рухом»: екран згас, а пристрій зрушили — увімкнути (є датчик руху, imu.h). Типово — ні
void setWakeOnMotion(bool on);

bool keepOn();               // «Не гасити екран» зі швидкої панелі: до вимкнення там або перезапуску
void setKeepOn(bool on);

std::string inhibitedBy(); // хто зараз не дає погасити екран ("" — ніхто). Під ui::Lock

void begin();                           // стежити за бездіяльністю (під ui::Lock)
bool onInput(const nilka::Event& e);    // з розбору вводу: true — подію з'їла заставка. Під ui::Lock
bool show();                            // зараз (перегляд у налаштуваннях); false — немає що. Під ui::Lock
bool active();
void screenOff();                       // вимкнути екран зараз. Під ui::Lock
void wake();                            // увімкнути, якщо вимкнено; відлік — спочатку. Під ui::Lock
// Lua screensaver.wake: екран спав чи йшла заставка — показати екран на holdMs і повернути, як було (0 — далі звичайний
// відлік; ввід — теж). Уже світив — лише не гасити раніше ніж за holdMs. Під ui::Lock
void interrupt(uint32_t holdMs = 0);

} // namespace screensaver
} // namespace ui
