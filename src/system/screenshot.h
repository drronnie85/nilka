#pragma once
// Знімок екрана в PNG: ~/screenshots/РРРР-ММ-ДД_ГГ-ХХ-СС.png (до синхронізації часу — shot-N.png).
// Кадр — повне перемальовування LVGL з перехопленням у flush (з усіма шарами: статусбар, шпалери, полотно Lua).
// Тригери: Select+Start (Лілка), shell `screenshot`, Lua sys.screenshot(), веб GET /screenshot.png.
#include <stdint.h>

#include <string>
#include <vector>

namespace ui {

bool captureScreen(uint16_t* buf); // ui.cpp: buf — w*h RGB565; будь-який таск, крім LVGL

// PNG у пам'ять; false — немає пам'яті. Не з LVGL-таску (бере ui::Lock).
bool screenshotPng(std::vector<uint8_t>& png);
// Зберегти; path порожній — у ~/screenshots (users::dataDir; root — nilka). Повертає шлях або "" (помилка — у err)
std::string screenshot(const std::string& path = "", std::string* err = nullptr);
void screenshotAsync(); // окремим таском + сповіщення (для комбінації кнопок)

} // namespace ui
