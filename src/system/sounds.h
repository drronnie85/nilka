#pragma once
// Системні звуки: короткий сигнал на рідкісні події, яких людина щойно не викликала сама (навігація, клаци — ні:
// для них feedback, вібро). Події й звідки береться звук:
//   налаштування користувача (особисті prefs "sounds": <подія> = "" — з теми, "off", шлях файлу або RTTTL)
//   -> звук теми (theme.lua: sounds = {...}) -> вбудований RTTTL ОС.
// Вихід ("sounds"/"output"): auto (динамік, якщо є, інакше баззер), speaker, buzzer, off. Файл грає лише динамік;
// на баззері — RTTTL того самого запису теми, інакше вбудований. Не частіше ніж раз на 2 с на подію; поки грає
// музика (потік audio) — мовчать.
// Події батареї й пристроїв (USB, низький заряд 15/5 %, BT-колонка, модуль розширення) відстежує сам — таск раз на секунду.
#include <string>

namespace ui {
namespace sounds {

enum class Event : uint8_t { Notify, Error, Charge, Discharge, BatteryLow, Screenshot, Connect, Disconnect, COUNT };

const char* name(Event e); // "notify" "error" "charge" "discharge" "battery_low" "screenshot" "connect" "disconnect"
bool fromName(const std::string& s, Event& e);
const char* builtin(Event e); // RTTTL ОС

void begin();
void play(Event e); // з будь-якого таску; не блокує й майже не бере стеку (грає таск "sounds")

// Налаштування (особисті)
std::string setting(Event e); // "" — з теми, "off", шлях (з '/') або RTTTL
void setSetting(Event e, const std::string& v);
enum class Output : uint8_t { Auto, Speaker, Buzzer, Off };
Output output();
void setOutput(Output o);
const char* outputName(Output o); // auto speaker buzzer off
// Прослухати: v — як setting ("" — що звучало б зараз); без обмеження частоти й без перевірки музики
bool preview(Event e, const std::string& v, std::string* err = nullptr);

} // namespace sounds
} // namespace ui
