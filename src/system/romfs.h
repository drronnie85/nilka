#pragma once
// /rom — вбудовані в прошивку файли ОС (tools/romfs.py з папки rom/): системні Lua-команди (/rom/bin, у кінці PATH)
// і бібліотеки (/rom/lua, у package.path). Лише читання; той самий файл на /flash чи /sd перекриває вбудований.
// ESP — масиви в прошивці, обслуговує проксі /flash (real("/rom/x") = "/flash/.rom/x"; fopen/opendir/stat — для всіх:
// shell, Lua, LVGL); симулятор — папка rom/ (nilka::fs).
namespace sys {

void mountRom(); // після nilka::begin()

} // namespace sys
