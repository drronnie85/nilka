#pragma once
// Користувачі й групи (як у Linux, без надмірної безпеки):
//   /etc/passwd  name:x:uid:gid:gecos:home:shell
//   /etc/group   name:x:gid:member,member
//   /etc/shadow  name:$5$salt$sha256hex  ("!" — вхід заборонено; читає лише root)
// Немає файлів — типові: root (uid 0) і nilka (uid 1000), пароль обох "nilka"; групи root (root), sudo (nilka).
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
constexpr const char* DEFAULT_USER = "nilka"; // застосунки з інтерфейсу (Lua з робочого столу, Files)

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
std::vector<Group> groups();
std::vector<std::string> groupsOf(const std::string& user); // основна група першою
bool inGroup(const std::string& user, const std::string& group);

bool check(const std::string& name, const std::string& pass); // вхід (пауза при невдачі — на тому, хто кличе)
bool hasPassword(const std::string& name); // не заблоковано ("!")
// Зміни — лише root (setPassword — ще й сам користувач; старий пароль перевіряє той, хто кличе)
bool setPassword(const std::string& name, const std::string& pass, std::string* err = nullptr);
bool add(const std::string& name, std::string* err = nullptr); // без пароля (заблоковано до passwd)
bool remove(const std::string& name, std::string* err = nullptr);
bool addToGroup(const std::string& user, const std::string& group, std::string* err = nullptr);
bool removeFromGroup(const std::string& user, const std::string& group, std::string* err = nullptr);

std::string homeOf(int uid);
// Дані застосунків, робочий стіл, знімки екрана — домашня папка користувача; root (інтерфейс, сервіси, sudo) діє від
// імені власника пристрою — nilka: стан і налаштування Lua-застосунку однакові з екрана, з оболонки й у сервісі
std::string dataHome();
// Папка в dataHome() ("desktop", "screenshots"); create — створити (разом з домашньою)
std::string dataDir(const char* name, bool create = false);
int current(); // uid поточного таску
std::string currentName();
bool isRoot();
bool become(const std::string& name); // поточний таск — від імені name (false — немає такого)
bool canSudo(const std::string& name); // root або член групи sudo

bool mayWrite(const std::string& path); // для поточного таску
bool mayRead(const std::string& path);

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

} // namespace users
