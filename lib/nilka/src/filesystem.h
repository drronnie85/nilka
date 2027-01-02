#pragma once
// Файлові системи: внутрішня flash (LittleFS, розділ "spiffs") і SD-картка (FAT).
//   ESP:       POSIX через VFS — "/flash/...", "/sd/..." (fopen/opendir теж працюють напряму)
//   симулятор: папки nilka_fs/flash і nilka_fs/sd у робочій папці
// Шляхи в API — завжди «пристроєві» ("/sd/music/a.mp3"); native() дає шлях для fopen/LVGL.
// (Файл не fs.h: на Windows <FS.h> з Arduino-ядра підхопив би наш.)
#include <stdint.h>
#include <stdio.h>

#include <functional>
#include <string>
#include <vector>

namespace nilka {
namespace fs {

constexpr const char* FLASH = "/flash";
constexpr const char* SD = "/sd";

struct Entry {
    std::string name; // без шляху
    bool dir;
    uint64_t size;
};
// Bind-монтування (як у Linux): будь-яка папка чи файл з /flash або /sd -> будь-який шлях (крім /, /flash, /sd),
// опційно лише читання. Таблиця — /etc/fstab ("SRC DST none bind[,ro]"), зберігається одразу.
// Ціль може бути вкладеною в іншу (/home/slua) чи нова в корені (/mnt) — її видно в списках батьківської папки.
// /home є завжди: домашні папки користувачів (/home/nilka, /home/root), за замовчуванням /sd/home — переживає перезапис flash
// (без картки — /flash/home).
constexpr const char* HOME = "/home";
constexpr const char* ETC = "/etc"; // вбудований: /sd/etc (без картки /flash/etc); тут fstab
// Тимчасові файли: вбудований /sd/tmp (без картки /flash/tmp), очищується при першому використанні після старту
constexpr const char* TMP = "/tmp";
// Змінні дані (журнали /var/log): вбудований /sd/var (без картки /flash/var)
constexpr const char* VAR = "/var";
// Програми з пакетів (/usr/apps, /usr/bin, /usr/lib): вбудований /sd/usr (без картки /flash/usr)
constexpr const char* USR = "/usr";
// Вбудовані файли ОС (лише читання): ESP — масиви в прошивці (setRom; обслуговує проксі /flash: real("/rom/x") =
// "/flash/.rom/x"), симулятор — папка rom/ у робочій папці
constexpr const char* ROM = "/rom";
struct RomFile {
    const char* path; // від кореня /rom: "/bin/lc.lua"
    const uint8_t* data;
    size_t size; // розмір файлу
    size_t packed; // 0 — data як є; інакше data + head — gzip цієї довжини (розпаковується з першим читанням за head)
    const uint8_t* code; // NILKA_LITE: байткод скрипта (tools/romfs.py); nullptr — немає
    size_t codeSize;
    size_t head; // перші head байтів data — як є (заголовок скрипта: його читають часто), стиснено лише решту
};
const RomFile* romFile(const std::string& path); // "/rom/..." або "/flash/.rom/..."; nullptr — немає (і в симуляторі)
// Розпакувати f.data + f.head (packed байт) рівно в f.size - f.head байт out; false — пошкоджено або немає пам'яті
using RomUnpack = bool (*)(const RomFile& f, uint8_t* out);
void setRom(const RomFile* files, size_t count, RomUnpack unpack); // ESP; у симуляторі не потрібна
struct Mount {
    std::string source; // справжній шлях (/flash/... чи /sd/...)
    std::string target;
    bool readOnly;
};
// Віртуальні файли (як у Linux) у /proc, /sys, /dev: вміст дає генератор при кожному відкритті, запис — обробник
// (отримує все записане при закритті файлу), потік — нескінченне читання (/dev/zero, /dev/random). Папки — неявні
// (з повних шляхів). /dev/null — порожній на читання, поглинає запис.
constexpr const char* PROC = "/proc";
constexpr const char* SYS = "/sys";
constexpr const char* DEV = "/dev";
constexpr const char* DEV_NULL = "/dev/null";
struct VirtualFile {
    std::function<std::string()> read;              // nullptr — лише запис
    std::function<bool(const std::string&)> write;  // nullptr — лише читання; false — помилка (fclose -> EOF)
    std::function<size_t(uint8_t*, size_t)> stream; // замість read: нескінченний потік
};
void addVirtual(const std::string& path, VirtualFile f); // повний шлях: "/sys/class/backlight/brightness"
void addProc(const std::string& name, std::function<std::string()> gen); // = addVirtual("/proc/" + name, {gen})
bool isVirtual(const std::string& path); // під /proc, /sys чи /dev
// Закрити файл з fs::open і дізнатися, чи вдався запис (віртуальний файл приймає дані лише при закритті;
// у симуляторі — ще й дочекатися його обробника). Для звичайних файлів — fclose() == 0.
bool close(FILE* f);
// Для реалізацій list/stat/open: шлях віртуальний — true і результат (open — FILE* або nullptr)
bool virtualList(const std::string& dir, std::vector<Entry>& out, bool& ok);
bool virtualStat(const std::string& path, Entry& out, bool& ok);
bool virtualOpen(const std::string& path, const char* mode, FILE*& f);
std::vector<Mount> mounts();
// false + err — причина (ціль уже змонтована — переписується)
bool bind(const std::string& source, const std::string& target, bool readOnly, std::string* err);
bool unbind(const std::string& target); // /home повертається на типову
bool readOnly(const std::string& path); // шлях на монтуванні "ro"
// Чи можна: mode nullptr чи з w/a/+ — писати (ro-монтування, /rom, права), інакше — читати (лише права).
// Права — хук (src/system/users): false — Permission denied (errno EACCES)
bool writable(const std::string& path, const char* mode = nullptr);
using AccessHook = bool (*)(const std::string& path, bool write);
void setAccessHook(AccessHook hook);
// Шлях без крапок і пробілів у кінці частин (FAT їх відкидає: "/sd/etc./x." — те саме, що "/sd/etc/x"); так його бачить хук
std::string canonical(const std::string& path);
bool isMountPoint(const std::string& path);
std::vector<std::string> roots(); // "/home", "/sd", "/flash", далі цілі bind у корені ("/etc", "/mnt"...)
void addMountPoints(const std::string& dir, std::vector<Entry>& out); // для list(): цілі, що лежать у dir
std::string home(); // куди вказує /home ("/sd/home")
bool setHome(const std::string& target); // = bind(target, "/home", rw)
// Шлях без псевдонімів: "/home/a" -> "/sd/home/a"; решта — як є
std::string real(const std::string& path);
// Корінь тому шляху ("/flash", "/sd") або nullptr
const char* volumeOf(const std::string& path);

// Flash (форматує, якщо не монтується) + спроба SD. Викликати після nilka::begin() (на Лілці SD на шині дисплея).
void begin();

bool mountSd(); // повторна спроба (картку вставили пізніше); true — змонтовано
void unmountSd();
// Форматувати SD у FAT (усе стирається!). Нечитабельну картку — теж. Після — /sd/home і /sd/etc заново.
bool formatSd();

// Посекторний доступ до SD (режим USB-флешки): sdRawOpen() відмонтовує FAT (/sd більше недоступна до перезапуску)
// і готує картку. Секторів — sdSectors() по sdSectorSize() байт. sim — false.
bool sdRawOpen();
uint32_t sdSectors();
uint32_t sdSectorSize();
bool sdRead(void* buf, uint32_t sector, uint32_t count);
bool sdWrite(const void* buf, uint32_t sector, uint32_t count);
bool mounted(const char* root); // FLASH, SD або ціль bind (змонтований том, на якому лежить її джерело)

struct Info {
    uint64_t total;
    uint64_t used;
};
bool info(const char* root, Info& out);

// Вміст папки: спершу папки, потім файли, за абеткою (без урахування регістру)
bool list(const std::string& dir, std::vector<Entry>& out);
bool stat(const std::string& path, Entry& out);

FILE* open(const std::string& path, const char* mode);
// Читання файлу без буфера (setvbuf _IONBF): fread у newlib тоді бере по байту — 30 КБ/с. Прочитано байтів; -1 — помилка
long readDirect(FILE* f, void* buf, size_t n);
bool remove(const std::string& path); // файл або порожня папка
bool removeAll(const std::string& path); // файл або папка з усім вмістом
// Ярлик (як у автозапуску й на робочому столі): файл "NAME.link", перший рядок — шлях цілі
bool isLink(const std::string& path);
// Ціль ярлика (рядок 1): абсолютна, відносна (від теки ярлика — повертається абсолютною) або "ui:NAME" (вбудований екран,
// system/uiopen.h — як є). "" — не прочитався
std::string readLink(const std::string& linkFile);
std::string readLinkArgs(const std::string& linkFile); // другий рядок ярлика — аргументи запуску (Lua), "" — немає
// Створити ярлик на target у dir: "<ім'я цілі>.link", зайняте — "<ім'я>-2.link"...; повертає шлях або ""
std::string makeLink(const std::string& dir, const std::string& target, const std::string& args = "");
bool mkdir(const std::string& path);
bool rename(const std::string& from, const std::string& to);

std::string native(const std::string& path);

// Багато дрібних файлів на SD підряд: поки об'єкт живий, дрібні записи збираються в пам'яті (до 2 с) і йдуть на картку пачками.
// Лише навколо самих записів: зникне живлення — пропаде зібране. finish() — дописати; false — картка не пише
class WriteBatch {
public:
    WriteBatch();
    ~WriteBatch() {
        finish();
    }
    WriteBatch(const WriteBatch&) = delete;
    WriteBatch& operator=(const WriteBatch&) = delete;
    bool finish();

private:
    bool done = false;
    bool ok = true;
};

// Утиліти для шляхів
std::string join(const std::string& dir, const std::string& name);
std::string resolve(const std::string& dir, const std::string& rel); // rel від dir (абсолютний — як є), без . і ..
std::string parent(const std::string& path);
std::string basename(const std::string& path);
std::string formatSize(uint64_t bytes); // "12 B", "3.4 KB", "1.2 MB"

} // namespace fs
} // namespace nilka
