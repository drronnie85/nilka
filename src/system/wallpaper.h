#pragma once
// Шпалери (prefs "wallpaper") — під усіма звичайними екранами (нижній шар LVGL): тема (нічого), колір, зображення (BMP/PNG/JPEG/GIF) з режимом розміщення
// як у Windows (по центру, замостити, розтягнути, вписати, заповнити) або Lua-скрипт (display.* малює під меню,
// без вводу; поки робочий стіл не видно — скрипт чекає в display.render()).
#include <cstdint>
#include <string>

#include <lvgl.h>

namespace ui {
namespace wallpaper {

enum class Mode { None, Color, Image, Lua };
enum class Fit { Center, Tile, Stretch, Fit, Fill };

// Шпалери — одне зображення на lv_layer_bottom; звичайні (не fullscreen) екрани при цьому прозорі
void attach(lv_obj_t* scr); // AppManager: кожен звичайний екран
bool active(); // шпалери є (не «нема») — AppManager анімує зсувом
void apply(); // перечитати налаштування й перемалювати (під ui::Lock)
// Заставка: поки path не порожній, замість налаштованих шпалер — цей файл (.lua або картинка/GIF) на весь екран, на чорному.
// Під ui::Lock; "" — назад до шпалер.
void setOverride(const std::string& path);

Mode mode();
Fit fit();
uint32_t color(); // 0xRRGGBB; також тло для «по центру»/«вписати»
std::string imagePath();
std::string scriptPath();

void setMode(Mode m);
void setFit(Fit f);
void setColor(uint32_t rgb);
void setImage(const std::string& path); // і режим Image
void setScript(const std::string& path); // і режим Lua

const char* modeName(Mode m); // англійською (для ui::tr)
const char* fitName(Fit f);
extern const char* const IMAGE_EXTS[]; // {"bmp", "png", "jpg", "jpeg", "gif", nullptr}

} // namespace wallpaper
} // namespace ui
