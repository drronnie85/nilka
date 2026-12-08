#pragma once
// ПК-симулятор nilka (Windows, Win32 GDI, без залежностей).
// Реалізує той самий апаратний шар, що й залізо: display/backlight/touch/encoder/keys + os.
// Тому ui, input (з жестами) і застосунки працюють без змін.
//
// Керування:
//   тач        — ліва кнопка миші (на круглому екрані — лише всередині кола)
//   енкодер    — колесо миші (вниз = за годинниковою); також стрілки, якщо на платі немає кнопок
//   кнопки     — стрілки, Z/Enter = A, X/Esc = B, C, V = D, Backspace = Select, Space = Start
// Параметри: --zoom N (масштаб вікна, за замовчуванням 2)

namespace nilka {
namespace sim {

void init(int argc, char** argv); // створює вікно; викликати з головного потоку до nilka::begin()
int run();                        // цикл повідомлень вікна; повертається, коли вікно закрито

} // namespace sim
} // namespace nilka
