#pragma once
// Вбудовані екрани за назвою — спільний реєстр для Lua ui.open/can_open і ярликів "ui:NAME" (рядок 2 — аргумент):
// files [шлях], folder_ro шлях, volume шлях, text файл, usbdrive, icon користувач, switch_user, logout, terminal,
// desktop тека (від ~/desktop або повний шлях).
// Реалізація — system/lua/systemui.cpp.
#include <string>

namespace uiopen {

constexpr const char* PREFIX = "ui:"; // ціль ярлика "ui:files"

bool available(const std::string& name); // є на цій платі
void open(const std::string& name, const std::string& arg); // під ui::Lock
const char* title(const std::string& name); // англійською (ui::tr); "" — немає такого
const char* icon(const std::string& name); // символ LVGL

// "ui:files" -> "files"; не ui: — ""
inline std::string nameOf(const std::string& target) {
    return target.rfind(PREFIX, 0) == 0 ? target.substr(3) : std::string();
}

} // namespace uiopen
