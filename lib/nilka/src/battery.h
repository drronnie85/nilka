#pragma once
// Батарея: рівень заряду за напругою на ADC через дільник (NILKA_BATTERY_PIN/MUL/DIV у boards/*.h).
// Лілка v2 — GPIO3, 33k/100k; Knob — GPIO1, 10k/10k від лінії живлення (там видно й USB: понад 4.4 В).
// Плата без батареї (NILKA_BATTERY_PIN < 0) — level() == -1.

namespace nilka {
namespace battery {

void begin();
int level(); // 0..100 %, -1 — батареї немає (або не під'єднана)
int millivolts(); // напруга батареї, 0 — немає
bool computer(); // на USB — комп'ютер (COM-порт) або режим USB-накопичувача, а не зарядка
bool external(); // живлення ззовні (USB): напруга вища, ніж дає батарея, або на USB — комп'ютер

} // namespace battery
} // namespace nilka
