#pragma once
// Системні налаштування звуку й вібро (prefs "sound": vol, vibro) і тактильний відгук на ввід:
// клац енкодера — короткий «тік», тап / A — клац (через 80 мс, щоб тап «Vibration: off» уже не вібрував).
// Викликається з dispatchInput (LVGL-таск, під Lock).
#include <input.h>

namespace ui {
namespace feedback {

void begin(); // застосувати збережене (гучність)
void reload(); // перечитати (новий користувач на екрані)
int volume();
void setVolume(int v); // 0..100, зберігає
bool vibro();
void setVibro(bool on); // зберігає
void onInput(const nilka::Event& e);

} // namespace feedback
} // namespace ui
