#pragma once
// Чи вистачить пам'яті на запуск: зрозуміла відмова замість падіння посеред роботи (таск без стека, WiFi чи TLS без
// внутрішньої RAM). Поріг — скільки має лишатись для всієї системи, а не лише для того, що запускають.
#include <string>

namespace memguard {

enum class Kind { App, Service, Command, Screen }; // Screen — екран на C++ (Файли, тека стола): таску немає, лише LVGL
// команда — найменший запас: щоб було чим звільнити пам'ять

// false — бракує (подробиці — в журнал); спершу звільняє, що можна (збережене TLS-з'єднання)
bool enough(Kind kind, const std::string& what);
bool ready(Kind kind); // те саме зараз: без журналу й звільнення

} // namespace memguard
