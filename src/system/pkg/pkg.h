#pragma once
// Пакетний менеджер nilka. Пакет — zip:
//   install.lua   — return { name="hello", version="1.0", title=, desc=, author=, main="hello.lua",
//                            depends={"other>=1.2"}, requires={"screen", "uart|ext"}, desktop="hello.lua", services={...},
//                            install=function(pkg) ... end, upgrade=function(pkg, old) ... end, remove=function(pkg) ... end }
//   app/...       — файли застосунку (за замовчуванням копіюються в app_dir = /usr/apps/NAME; /usr — /sd/usr, без SD /flash/usr)
//   будь-що інше  — копіюють хуки (pkg.copy)
// Поля читаються в пісочниці (лише string/table/math, без доступу до ФС); хуки — під час дії, у такій самій, плюс
// таблиця pkg і statusbar.layout/set_layout. pkg.* пише лише в app_dir, /usr/bin, /usr/lib, /usr/share і не чіпає
// файлів та сервісів інших пакетів.
// Дозволи: усі @permission скриптів архіву (Info::permissions) показують перед встановленням; встановлений скрипт із
// неоголошеним — помилка. Сервіси працюють від users::DEFAULT_USER, тобто з дозволами; від root — лише з полем
// root = "навіщо" і згодою того, хто ставить (Options::root).
// requires — залізо (system/caps.h); чого немає — встановлення відмовляє (Options::force — все одно).
// Без install() — типова дія: app/ -> app_dir, desktop (рядок або список) -> ярлики, services -> сервіси.
// upgrade(pkg, old) — замість install() при оновленні (немає — install()). Старі файли видаляються перед оновленням,
// дані (~/appdata/... кожного користувача) не чіпаються. remove(pkg) — перед видаленням файлів (копія install.lua — у базі).
// Усе, що створюють pkg.copy/write/mkdir/desktop/service, записується в /var/lib/pkg/NAME.list і прибирається при видаленні.
// Майбутнє (apt): /etc/pkg/sources.list — репозиторії з індексом тих самих полів + URL zip.
#include <string>
#include <vector>

#include "system/perm.h"

namespace shell {
class Output;
}

namespace pkg {

constexpr const char* DB = "/var/lib/pkg";

struct Info {
    std::string name, version, title, desc, author;
    std::string main; // головний скрипт (абсолютний; "" — немає)
    std::string appDir;
    std::vector<std::string> depends;
    std::vector<std::string> needs; // requires з install.lua (слово requires зарезервоване в C++20)
    std::string source; // звідки встановлено (шлях zip)
    std::string root; // навіщо сервісам права root ("" — не просить)
    std::vector<perm::Need> permissions; // що просять скрипти (пояснення — без перекладу для архіву)
    bool hasRemoveHook = false;
};

std::string appsRoot(); // /usr/apps
std::string binDir(); // команди пакетів (bin/ архіву, pkg.dirs().bin): /usr/bin
std::string libDir(); // спільні Lua-бібліотеки (lib/ архіву, pkg.dirs().lib; у package.path): /usr/lib
std::string deskletsDir(); // каталог віджетів стола (ярлики; install.lua desklets, pkg.desklet): /usr/share/desklets
std::string appletsDir(); // каталог віджетів статусбару (install.lua applets, pkg.applet): /usr/share/applets
std::string keyboardsDir(); // розкладки клавіатури (keyboards/ архіву, pkg.dirs().keyboards; system/keyboard.h)
std::string settingsDir(); // пункти Параметрів (settings/ архіву, pkg.dirs().settings; доповнює /rom/share/settings)
std::string manDir(); // сторінки man (man/МОВА/КОМАНДА.md архіву, pkg.dirs().man; rom/bin/man.lua): /usr/share/man
std::string themesDir(); // теми інтерфейсу (themes/ архіву, pkg.dirs().themes; system/theme.h): /usr/share/themes
// <0 / 0 / >0 — як strcmp, по числах через крапку ("1.10" > "1.9")
int compareVersions(const std::string& a, const std::string& b);
// Залежність "uart>=1.1" -> name "uart", op ">=", ver "1.1" (без версії — op і ver порожні). false — не ім'я пакета
bool parseDep(const std::string& dep, std::string& name, std::string& op, std::string& ver);
// Чи підходить версія під op/ver (op "" — будь-яка): >= > = == <= <
bool versionOk(const std::string& version, const std::string& op, const std::string& ver);
// Встановлені пакети, що залежать від name (за іменем)
std::vector<std::string> neededBy(const std::string& name);

// Поля install.lua й дозволи скриптів з архіву (без встановлення)
bool readPackage(const std::string& zipPath, Info& out, std::string* err = nullptr);

struct Options {
    bool force = false; // та сама / старіша версія, немає заліза з requires — все одно встановити
    bool noDeps = false;
    bool root = false; // згода на сервіси від root (Info::root)
    std::string source; // звідки (URL репозиторію) — у info замість шляху zip
};
// Встановити / оновити. Повідомлення — в out (може бути nullptr — у лог)
bool install(const std::string& zipPath, shell::Output* out, const Options& o, std::string* err = nullptr);
// Видалити; purge — ще й дані застосунку (~/appdata/... усіх користувачів)
bool remove(const std::string& name, bool purge, shell::Output* out, std::string* err = nullptr);

std::vector<Info> installed(); // за іменем
bool get(const std::string& name, Info& out); // permissions — порожні: perm::packageNeeds
std::vector<std::string> files(const std::string& name); // записи .list ("f шлях", "d шлях", "s сервіс")
std::vector<std::string> dataDirs(const std::string& name); // папки appdata скриптів пакета (наявні)
std::string owner(const std::string& path); // пакет, якому належить файл ("" — нікому)

} // namespace pkg
