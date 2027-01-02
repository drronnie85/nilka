#pragma once
// Zip-архіви (пакети nilka, команди zip/unzip, резервні копії): центральний каталог, методи stored (0) і deflate (8),
// CRC32. Розпакування — потоком (gz::inflate, ~40 КБ пам'яті), файл будь-якого розміру до 4 ГБ; стиснення — lodepng
// цілком у PSRAM, тож лише до DEFLATE_MAX, більші — stored потоком. Zip64, шифрування — ні.
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace zip {

constexpr uint32_t MAX_ENTRY = 8u * 1024 * 1024; // Reader::read — файл цілком у пам'ять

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
    using Keep = std::function<bool(const Entry&)>;
    // keep — які записи тримати в пам'яті (nullptr — усі): у базі пультів їх 2000, без PSRAM список не вміщається
    bool open(const std::string& path, std::string* err = nullptr, const Keep& keep = nullptr);
    void close();
    const std::vector<Entry>& entries() const {
        return list;
    }
    const Entry* find(const std::string& name) const;
    // Розпакувати в пам'ять (рядок — двійкові дані теж)
    bool read(const Entry& e, std::string& out, std::string* err = nullptr);
    // Лише початок (out) — доки more(out) просить далі; запис усе одно читається до кінця, CRC звірено
    bool head(const Entry& e, std::string& out, const std::function<bool(const std::string&)>& more, std::string* err = nullptr);
    // Розпакувати у файл (папки створює)
    bool extract(const Entry& e, const std::string& dst, std::string* err = nullptr);
    bool test(const Entry& e, std::string* err = nullptr); // прочитати й звірити CRC, нічого не писати

private:
    using Sink = std::function<bool(const uint8_t*, size_t)>;
    bool stream(const Entry& e, const Sink& out, std::string* err, FILE* written = nullptr); // written — куди пише out. Дані шматками; розмір і CRC звірено наприкінці
    FILE* f = nullptr;
    std::vector<Entry> list;
};

// Запис архіву. Файли до DEFLATE_MAX (крім уже стиснених: jpg png gif mp3 zip ...) — deflate, якщо це менше;
// решта — stored потоком (заголовок дописується після даних). Часи — поточний місцевий (або 1980-01-01).
class Writer {
public:
    static constexpr uint32_t DEFLATE_MAX = 1024u * 1024;
    ~Writer();
    bool open(const std::string& path, std::string* err = nullptr);
    // name — шлях в архіві (без '/' на початку); compress = false — лише stored
    bool addFile(const std::string& name, const std::string& src, bool compress = true, std::string* err = nullptr);
    bool addData(const std::string& name, const std::string& data, std::string* err = nullptr);
    bool addDir(const std::string& name, std::string* err = nullptr); // "name/"
    bool close(std::string* err = nullptr); // центральний каталог; false — архів зіпсований (видалено)
    void abort();                           // закрити й видалити незавершений архів
    size_t count() const {
        return list.size();
    }

private:
    bool put(const std::string& name, uint16_t method, uint32_t crc, uint32_t csize, uint32_t size,
             const uint8_t* data, std::string* err);
    bool header(const Entry& e);
    FILE* f = nullptr;
    std::string path;
    std::vector<Entry> list;
    uint16_t dosTime = 0, dosDate = (1 << 5) | 1;
};

// Безпечне ім'я з архіву: без "..", абсолютних шляхів і '\\'
bool safeName(const std::string& name);

} // namespace zip
