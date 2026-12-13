#pragma once
// Читання zip-архівів (пакети nilka): центральний каталог, методи stored (0) і deflate (8),
// перевірка CRC32. Файл розпаковується цілком у PSRAM (inflate — lodepng зі складу LVGL), тож
// окремий файл архіву — до MAX_ENTRY. Zip64, шифрування — ні.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace zip {

constexpr uint32_t MAX_ENTRY = 8u * 1024 * 1024;

struct Entry {
    std::string name; // шлях в архіві ("app/x.lua"; папки закінчуються '/')
    uint16_t method = 0;
    uint32_t crc = 0, csize = 0, size = 0;
    uint32_t local = 0; // зсув локального заголовка
    bool dir() const {
        return !name.empty() && name.back() == '/';
    }
};

class Reader {
public:
    ~Reader();
    bool open(const std::string& path, std::string* err = nullptr);
    void close();
    const std::vector<Entry>& entries() const {
        return list;
    }
    const Entry* find(const std::string& name) const;
    // Розпакувати в пам'ять (рядок — двійкові дані теж)
    bool read(const Entry& e, std::string& out, std::string* err = nullptr);
    // Розпакувати у файл (папки створює)
    bool extract(const Entry& e, const std::string& dst, std::string* err = nullptr);

private:
    bool readRaw(const Entry& e, uint8_t*& data, size_t& n, std::string* err);
    FILE* f = nullptr;
    std::vector<Entry> list;
};

// Безпечне ім'я з архіву: без "..", абсолютних шляхів і '\\'
bool safeName(const std::string& name);

} // namespace zip
