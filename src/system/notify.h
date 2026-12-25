#pragma once
// Коротке спливаюче повідомлення поверх усього (lv_layer_top): пігулка виїжджає знизу, тримається ms і ховається.
// Кілька — по черзі; від 30 с — «триває...» (копія, відновлення): наступне повідомлення його замінює.
// Можна викликати з будь-якого таску.
#include <stdint.h>

#include <string>

typedef struct _lv_obj_t lv_obj_t;

namespace ui {

// Звук (system/sounds.h): Info — «notify», Error — «error», Silent — без звуку (свій звук уже є, напр. знімок)
enum class NotifyKind : uint8_t { Info, Error, Silent };
void notify(const std::string& text, uint32_t ms = 2500, NotifyKind kind = NotifyKind::Info);
bool notifyActive(); // зараз щось показано (під Lock)
// Пігулка, що зараз на екрані (nullptr — нема), serial — новий для кожного повідомлення. Під Lock.
lv_obj_t* notifyPill(uint32_t* serial);

} // namespace ui
