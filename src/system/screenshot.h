#pragma once
// Знімок екрана в PNG: ~/screenshots/РРРР-ММ-ДД_ГГ-ХХ-СС.png (до синхронізації часу — shot-N.png).
// Кадр — повне перемальовування LVGL з перехопленням у flush (з усіма шарами: статусбар, шпалери, полотно Lua).
// Тригери: Select+Start (Лілка), shell `screenshot`, Lua sys.screenshot(), веб GET /screenshot.png.
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

namespace ui {

// ui.cpp: row(y, w пікселів RGB565) — згори вниз; будь-який таск, крім LVGL
bool captureScreen(const std::function<void(int, const uint16_t*)>& row);
#if NILKA_LITE
// Полотно без PSRAM має один буфер: скрипт кличе це між кадрами й чекає, доки знімок (якщо його просять) забере цілий кадр
void frameDone();
#endif

// PNG у пам'ять; false — немає пам'яті. Не з LVGL-таску (бере ui::Lock).
bool screenshotPng(std::vector<uint8_t>& png);
// Зберегти; path порожній — у ~/screenshots (users::dataDir; root — nilka). Повертає шлях або "" (помилка — у err)
std::string screenshot(const std::string& path = "", std::string* err = nullptr);
void screenshotAsync(); // окремим таском + сповіщення (для комбінації кнопок)

} // namespace ui
