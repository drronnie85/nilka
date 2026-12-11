#pragma once
// Файлові системи: внутрішня flash (LittleFS, розділ "spiffs") і SD-картка (FAT).
//   ESP:       POSIX через VFS — "/flash/...", "/sd/..." (fopen/opendir теж працюють напряму)
//   симулятор: папки nilka_fs/flash і nilka_fs/sd у робочій папці
// Шляхи в API — завжди «пристроєві» ("/sd/music/a.mp3"); native() дає шлях для fopen/LVGL.
// (Файл не fs.h: на Windows <FS.h> з Arduino-ядра підхопив би наш.)
#include <stdint.h>
#include <stdio.h>

#include <string>
#include <vector>

namespace nilka {
namespace fs {

constexpr const char* FLASH = "/flash";
constexpr const char* SD = "/sd";

// Flash (форматує, якщо не монтується) + спроба SD. Викликати після nilka::begin() (на Лілці SD на шині дисплея).
void begin();

bool mountSd(); // повторна спроба (картку вставили пізніше); true — змонтовано
void unmountSd();

// Посекторний доступ до SD (режим USB-флешки): sdRawOpen() відмонтовує FAT (/sd більше недоступна до перезапуску)
// і готує картку. Секторів — sdSectors() по sdSectorSize() байт. sim — false.
bool sdRawOpen();
uint32_t sdSectors();
uint32_t sdSectorSize();
bool sdRead(void* buf, uint32_t sector, uint32_t count);
bool sdWrite(const void* buf, uint32_t sector, uint32_t count);
bool mounted(const char* root);

struct Info {
    uint64_t total;
    uint64_t used;
};
bool info(const char* root, Info& out);

struct Entry {
    std::string name; // без шляху
    bool dir;
    uint64_t size;
};
// Вміст папки: спершу папки, потім файли, за абеткою (без урахування регістру)
bool list(const std::string& dir, std::vector<Entry>& out);
bool stat(const std::string& path, Entry& out);

FILE* open(const std::string& path, const char* mode);
bool remove(const std::string& path); // файл або порожня папка
bool removeAll(const std::string& path); // файл або папка з усім вмістом
bool mkdir(const std::string& path);
bool rename(const std::string& from, const std::string& to);

std::string native(const std::string& path);

// Утиліти для шляхів
std::string join(const std::string& dir, const std::string& name);
std::string parent(const std::string& path);
std::string basename(const std::string& path);
std::string formatSize(uint64_t bytes); // "12 B", "3.4 KB", "1.2 MB"

} // namespace fs
} // namespace nilka
