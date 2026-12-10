#pragma once
// Коротке спливаюче повідомлення поверх усього (lv_layer_top): пігулка виїжджає знизу, тримається ms і ховається.
// Кілька — по черзі. Можна викликати з будь-якого таску.
#include <stdint.h>

#include <string>

namespace ui {

void notify(const std::string& text, uint32_t ms = 2500);
bool notifyActive(); // зараз щось показано (під Lock)

} // namespace ui
