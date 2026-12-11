#pragma once
// Shell через COM-порт (USB Serial) — той самий термінал, що й у telnet (shell::Terminal), без пароля
// (фізичний доступ). Таск консолі (24 КБ, як telnet) запускається лише на перше введення: маленький сторож
// зі стеком у PSRAM чекає байтів; 15 хв без введення / ^D / exit — консоль закривається до наступного введення.
// Лог системи (os::log) іде в той самий порт.

namespace serialconsole {

void begin();

} // namespace serialconsole
