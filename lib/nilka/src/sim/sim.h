#pragma once
// ПК-симулятор nilka (Windows, Win32 GDI, без залежностей).
// Реалізує той самий апаратний шар, що й залізо: display/backlight/touch/encoder/keys + os.
// Тому ui, input (з жестами) і застосунки працюють без змін.
//
// Керування:
//   тач        — ліва кнопка миші (на круглому екрані — лише всередині кола)
//   енкодер    — колесо миші (вниз = за годинниковою); також стрілки, якщо на платі немає кнопок
//   кнопки     — стрілки, Z/Enter = A, X/Esc = B, C, V = D, Backspace = Select, Space = Start
// Параметри: --zoom N (масштаб вікна, за замовчуванням 2), --kbd — клавіатура ПК як фізична клавіатура пристрою (тоді
// кнопки — лише через неї: стрілки, Enter = A, Esc = B...),
// --script "..." — сценарій, --stdin — ті самі команди рядками зі stdin, після кожного рядка у stdout "@ok" (автотести).
// NILKA_SIM_PORTS=N (оточення) — усі порти серверів зсунуто на N: кілька симуляторів водночас.

#include <cstdint>
#include <string>

namespace nilka {
namespace sim {

void init(int argc, char** argv); // створює вікно; викликати з головного потоку до nilka::begin()
// Текст на екрані для сценаріїв (команда text): рядки "x y w h ВИБРАНО(0|1) ТЕКСТ" видимих написів. Ставить ui.
extern std::string (*screenText)();

// Команда ram: вдаване вільне, КБ (0 — звичайне) — для memguard
inline volatile uint32_t freeRamKb = 0, freePsramKb = 0;

int run(); // цикл повідомлень вікна; повертається, коли вікно закрито

} // namespace sim
} // namespace nilka
