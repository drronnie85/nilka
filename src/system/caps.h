#pragma once
// Можливості пристрою для вимог пакетів і скриптів (requires = {"screen", "wifi", "uart|ext"}):
//   screen round touch encoder keys audio mic buzzer vibro btaudio wifi sd psram uart (= serial) ext
// "a|b" — досить будь-якої. Невідоме ім'я — немає.
#include <string>
#include <vector>

namespace sys {

bool has(const std::string& cap); // одна можливість
bool satisfies(const std::string& req); // "uart|ext"
std::vector<std::string> missing(const std::vector<std::string>& reqs); // невиконані вимоги (як записані)
std::vector<std::string> capabilities(); // що є на цьому пристрої

} // namespace sys
