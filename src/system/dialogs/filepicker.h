#pragma once
// Вибір файлу чи папки (file picker): переходи по папках в одному вікні, корінь — /home, /sd, /flash.
//
//   ui::pickFile(ui::tr("Image"), "/sd", {"png", "jpg"}, [](const std::string& p) { ... });
//   ui::pickFolder(ui::tr("Home folder"), "/sd", [](const std::string& p) { ... });
//
// startDir — поточний вибір: файл (у режимі папки — папка) відкриває свою папку з ним підсвіченим, папка в режимі
// файлу — відкривається; "" — корінь.
// exts — розширення без крапки, будь-який регістр; порожньо — усі файли. Папки — з "/" в кінці.
// «< Назад» — на рівень вище (у корені — скасувати); Back-жест — скасувати. Колбек — наступним циклом LVGL
// після закриття (можна відкривати / закривати застосунки); при скасуванні не викликається.
#include <functional>
#include <string>
#include <vector>

#include "system/app.h"

namespace ui {

using PickCallback = std::function<void(const std::string& path)>;

App* makeFilePicker(std::string title, std::string startDir, std::vector<std::string> exts, bool folder, PickCallback cb);
void pickFile(std::string title, std::string startDir, std::vector<std::string> exts, PickCallback cb);
void pickFolder(std::string title, std::string startDir, PickCallback cb);

} // namespace ui
