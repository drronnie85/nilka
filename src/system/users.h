#pragma once
// Користувачі й групи (як у Linux, без надмірної безпеки):
//   /etc/passwd  name:x:uid:gid:gecos:home:shell
//   /etc/group   name:x:gid:member,member
//   /etc/shadow  name:$5$salt$sha256hex  ("!" — вхід заборонено; читає лише root)
// Немає файлів — типові: root (uid 0) і nilka (uid 1000, sudo), пароль обох "nilka".
// Ще є системний service (uid 900): від нього працюють сервіси пакетів. Він є завжди, хоч би що було у файлах; без пароля,
// входу й sudo, видалити чи змінити його не можна. Домашня /var/lib/service закрита для інших: туди ходить лише сам
// застосунок (його спільна тека appdata, perm::ownDir) і root.
// Вимкнений користувач — "!" перед хешем у shadow (як usermod -L): не входить ніде (інтерфейс, telnet, FTP, Web, su).
// Файли з'являються з першою зміною (passwd, useradd...). /etc — на картці, без неї — /flash/etc.
// Домашні папки: /home/<ім'я> (root — /home/root). Не-root пише в /home лише у своїй (чужі — тільки читати).
//
// Хто діє — uid поточного таску (nilka::os::uid; нові таски його успадковують). Системні таски — root.
// Права (хук у nilka::fs): не-root не пише в /etc, /var, /usr, /sys (і їхні справжні папки на /sd і /flash) та в чужі
// домашні папки; не читає /etc/shadow. Решта — усім. Системні дії (reboot, prefs, wifi, сервіси, пакети,
// монтування) — лише root (needRoot у Lua / командах); sudo — для членів групи sudo.
#include <string>
#include <vector>

namespace users {

constexpr int ROOT_UID = 0;
constexpr const char* DEFAULT_USER = "nilka"; // власник пристрою: автовхід за замовчуванням
constexpr const char* SERVICE_USER = "service"; // системний: сервіси пакетів
constexpr int SERVICE_UID = 900;
constexpr const char* SERVICE_HOME = "/var/lib/service";

struct User {
    std::string name;
    int uid = 0, gid = 0;
    std::string home, shell = "/bin/sh";
};

struct Group {
    std::string name;
    int gid = 0;
    std::vector<std::string> members;
};

void begin(); // хук прав у fs (після монтування)

std::vector<User> list();
bool find(const std::string& name, User& out);
bool byUid(int uid, User& out);
std::string nameOf(int uid); // невідомий — число
bool isSystem(const std::string& name); // service: не показувати серед людей
std::vector<Group> groups();
std::vector<std::string> groupsOf(const std::string& user); // основна група першою
bool inGroup(const std::string& user, const std::string& group);

bool check(const std::string& name, const std::string& pass); // вхід (пауза при невдачі — на тому, хто кличе)
// Вхід по мережі (telnet, FTP, web): check + обмеження перебору для джерела (IP): після 5 невдач поспіль джерело
// заблоковано на 30 с, далі кожна невдача — удвічі довше (до 15 хв); 15 хв без невдач — лічильник з нуля. Поки
// заблоковано — false без перевірки пароля. Успіх скидає лічильник.
bool checkRemote(const std::string& name, const std::string& pass, const std::string& source);
bool defaultPassword(const std::string& name); // пароль досі типовий ("nilka") — попередити при вході
bool hasPassword(const std::string& name); // пароль задано (навіть якщо вимкнений)
bool enabled(const std::string& name); // може входити: пароль задано і не вимкнений
// Вимкнути/увімкнути (лише root): не можна вимкнути останнього ввімкненого і того, хто зараз в інтерфейсі;
// увімкнути — лише з паролем. Вимкнули того, хто входить автоматично, — автовхід вимикається (вибір користувача)
bool setEnabled(const std::string& name, bool on, std::string* err = nullptr);
// Зміни — лише root (setPassword — ще й сам користувач; старий пароль перевіряє той, хто кличе)
bool setPassword(const std::string& name, const std::string& pass, std::string* err = nullptr);
bool add(const std::string& name, std::string* err = nullptr); // без пароля (заблоковано до passwd)
bool remove(const std::string& name, std::string* err = nullptr);
bool addToGroup(const std::string& user, const std::string& group, std::string* err = nullptr);
bool removeFromGroup(const std::string& user, const std::string& group, std::string* err = nullptr);

std::string homeOf(int uid);
// Іконка користувача — ~/.face (як у Linux): символ LVGL або шлях картинки; "" — типова (вирішує інтерфейс)
std::string icon(const std::string& name);
bool setIcon(const std::string& name, const std::string& value, std::string* err = nullptr); // root або сам; "" — типова
// Дані застосунків, робочий стіл, знімки екрана — домашня папка користувача; root (інтерфейс, сервіси, sudo) діє від
// імені власника пристрою — nilka: стан і налаштування Lua-застосунку однакові з екрана, з оболонки й у сервісі
std::string dataHome();
// Папка в dataHome() ("desktop", "screenshots"); create — створити (разом з домашньою)
std::string dataDir(const char* name, bool create = false);
// Свій робочий стіл (~/desktop). Поки його немає — показується типовий з /rom/share/desktop (новий користувач, скинутий
// стіл, немає SD). own — для зміни: немає — спершу скопіювати типовий у ~/desktop; повертає ~/desktop
std::string desktop(bool own = false);
constexpr const char* DEFAULT_DESKTOP = "/rom/share/desktop";
bool hasOwnDesktop();
void resetDesktop(); // прибрати ~/desktop — знову типовий
// Ярлики змінились (desktop.add/remove, пакети) — робочий стіл на екрані перечитає
void desktopChanged();
uint32_t desktopSerial();
int current(); // uid поточного таску
std::string currentName();
bool isRoot();
bool become(const std::string& name); // поточний таск — від імені name (false — немає такого: uid НЕ змінено)
// Від імені того, хто в інтерфейсі; ще ніхто не ввійшов — service. Root не лишається ніколи
void becomeSession();
bool isAdmin(); // поточний таск — root або користувач із sudo (спільні налаштування й дозволи сервісів)
// Чи може uid бачити екран (знімок): root, із sudo або той, хто за екраном. Іншим у telnet / web чужий екран — не їхня справа
bool maySeeScreen(int uid);
bool canSudo(const std::string& name); // root, член групи sudo або є рядок у /etc/sudoers, /etc/sudoers.d/*
// "nilka ALL=(ALL) NOPASSWD: ALL" (чи "%група ... NOPASSWD: ...") — sudo без пароля
bool sudoNoPassword(const std::string& name);

// Сеанс інтерфейсу: хто увійшов (екран входу або автовхід). LVGL-таск лишається root (системний інтерфейс), а від
// імені користувача сеансу — застосунки (Lua), дані (dataHome), дії з файлами у Files (AsSession). "" — ще не увійшли
std::string session();
void setSession(const std::string& name);
int sessionUid(); // uid користувача сеансу (немає — root)
bool sessionAdmin(); // може керувати системою з інтерфейсу (sudo або root): повні Settings
// Автовхід (prefs "ui"/"autologin", за замовчуванням nilka): "" — при старті вибір користувача і пароль
std::string autoLogin();
void setAutoLogin(const std::string& name);

// Особисті налаштування користувача сеансу (шпалери, статусбар, мова, звук): файл ~/.config/nilka/<base>.conf
// (key=value; пише сам користувач або root); немає свого значення / до входу — спільне з prefs "<base>"
// значення — спільне з "<base>" (типове для всіх; до входу — лише воно)
int prefInt(const char* base, const char* key, int def);
std::string prefString(const char* base, const char* key, const char* def = "");
void putPrefInt(const char* base, const char* key, int v);
void putPrefString(const char* base, const char* key, const std::string& v);

bool mayWrite(const std::string& path); // для поточного таску
bool mayRead(const std::string& path);
// Куди пише лише root (/etc /var /usr /rom і їхні справжні папки, домашня root): звідси можна запускати код від root —
// сервіс root з exec= у папці, куди пише звичайний користувач, той підмінив би (або поклав поруч модуль для require)
bool rootOnlyPath(const std::string& path);
bool servicePath(const std::string& path); // у домашній service (без читання файлів)
bool systemPath(const std::string& path); // те саме без домашньої root (без читання файлів — можна з хука ФС)

// Тимчасово root у цьому таску (читання /etc/shadow, запис /etc/passwd)
class AsRoot {
public:
    AsRoot();
    ~AsRoot();
    AsRoot(const AsRoot&) = delete;
    AsRoot& operator=(const AsRoot&) = delete;

private:
    int prev;
};

// Тимчасово від імені користувача сеансу інтерфейсу (дії з файлами з Files: права як у нього)
class AsSession {
public:
    AsSession();
    ~AsSession();
    AsSession(const AsSession&) = delete;
    AsSession& operator=(const AsSession&) = delete;

private:
    int prev;
};

} // namespace users
