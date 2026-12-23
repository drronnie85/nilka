#pragma once
// Питання «так / ні»: заголовок і текст на підкладці, знизу в ряд кнопки «Так» (зелена) і «Ні» (червона).
//
//   ui::ask(ui::tr("Delete?"), name, [p](bool yes) { if (yes) fs::removeAll(p); }, false);
//
// defaultYes — яку кнопку вибрано на старті (небезпечні дії — false). Колбек викликається наступним циклом
// LVGL після закриття діалогу (можна відкривати / закривати застосунки). Back — скасування: колбек не
// викликається.
#include <functional>
#include <string>

#include "system/app.h"

namespace ui {

using AskCallback = std::function<void(bool yes)>;

// Створити, не відкриваючи (напр. щоб поставити setOnClose)
App* makeAsk(std::string title, std::string text, AskCallback onAnswer, bool defaultYes = true);
// Створити і відкрити
void ask(std::string title, std::string text, AskCallback onAnswer, bool defaultYes = true);
// Питання системи про застосунок (дозвіл, права адміністратора): значок щита, вибрано «Ні»; перші пів секунди дотики й
// клавіші не діють (палець, що грав у гру, не натисне «Так»). check — підпис перемикача ("" — без нього)
App* makeSystemAsk(std::string title, std::string text, std::string check, std::function<void(bool yes, bool checked)> onAnswer);

} // namespace ui
