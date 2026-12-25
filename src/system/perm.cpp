#include "perm.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <set>

#include <lvgl.h> // LV_SYMBOL_*
#include <nilka.h>

#include "system/i18n.h"
#include "system/lua/manifest.h"
#include "system/pkg/pkg.h"
#include "system/shell/shell.h"
#include "system/svc.h"
#include "system/users.h"

namespace fs = nilka::fs;
namespace os = nilka::os;

namespace perm {

namespace {

constexpr const char* DIR = "/etc/permissions";
constexpr const char* PKG = "pkg:";
// Папка для розробки: розділ [dev:/home/USER/...] з trust=allow. Скрипт звідти має DEV замість sha256 — зміна файлу не
// скидає відповідей. Прибрали папку — DEV не збігається з хешем, і відповіді звідти більше не діють
constexpr const char* DEV_DIR = "dev:";
constexpr const char* DEV = "dev";

std::string lower(std::string s) {
    for (char& c : s)
        c = char(tolower((unsigned char)c));
    return s;
}

bool under(const std::string& path, const std::string& dir) {
    if (dir.empty())
        return false;
    if (dir == "/")
        return true;
    return path == dir || (path.size() > dir.size() && path.compare(0, dir.size(), dir) == 0 && path[dir.size()] == '/');
}

bool starts(const std::string& s, const char* p) {
    return s.compare(0, strlen(p), p) == 0;
}

bool ends(const std::string& s, const char* e) {
    const size_t n = strlen(e);
    return s.size() >= n && s.compare(s.size() - n, n, e) == 0;
}

// Порівнюваний вигляд шляху: справжнє місце на томі, без регістру (FAT) і крапок у кінці
std::string key(const std::string& path) {
    return lower(fs::real(fs::canonical(shell::resolvePath("/", path))));
}

// Стан, доступний з хука ФС: під mutex — жодних файлів
struct Running {
    std::string id, user, title, script, sha;
    bool screen = false;
    int pid = 0;
    std::vector<Need> needs;
    std::map<std::string, bool> session; // відповіді до закриття
    std::set<std::string> noticed;
    std::vector<std::string> files, folders; // вибране користувачем (key)
    std::vector<std::string> ownRead, ownWrite; // папка скрипта; своя appdata
    std::string home; // key домашньої
};

struct Saved {
    std::string sha;
    std::map<std::string, Answer> answers;
};
using Conf = std::map<std::string, Saved>; // id -> ...

std::recursive_mutex mtx;
using Guard = std::lock_guard<std::recursive_mutex>;
std::map<int, Running> running;
int nextTag = 1;
std::map<std::string, Conf> confs; // користувач -> його файл (кеш)
std::recursive_mutex ioMutex; // читання й запис файлів; брати до mtx

std::string confFile(const std::string& user) {
    return std::string(DIR) + "/" + user + ".conf";
}

// Ядро читає й пише сховище саме, від імені root
struct Kernel {
    users::AsRoot root;
    os::NoAppTag tag;
};

void loadConf(const std::string& user) {
    std::lock_guard<std::recursive_mutex> io(ioMutex);
    Conf c;
    {
        const Kernel k;
        if (FILE* f = fs::open(confFile(user), "r")) {
            char b[400];
            Saved* cur = nullptr;
            while (fgets(b, sizeof(b), f)) {
                std::string l = b;
                while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' '))
                    l.pop_back();
                if (l.empty() || l[0] == '#')
                    continue;
                if (l[0] == '[' && l.back() == ']') {
                    cur = &c[l.substr(1, l.size() - 2)];
                    continue;
                }
                const size_t eq = l.find('=');
                if (!cur || eq == std::string::npos)
                    continue;
                const std::string n = l.substr(0, eq), v = l.substr(eq + 1);
                if (n == "sha256")
                    cur->sha = v;
                else if ((n == "*" || wellFormed(n)) && (v == "allow" || v == "deny"))
                    cur->answers[n] = v == "allow" ? Answer::Allow : Answer::Deny;
            }
            fs::close(f);
        }
    }
    Guard g(mtx);
    confs[user] = std::move(c);
}

bool saveConf(const std::string& user) {
    std::lock_guard<std::recursive_mutex> io(ioMutex);
    std::string text = "# nilka: app permissions (perm; Settings - Apps - Permissions)\n";
    bool any = false;
    {
        Guard g(mtx);
        for (const auto& a : confs[user]) {
            if (a.second.answers.empty())
                continue;
            any = true;
            text += "\n[" + a.first + "]\n";
            if (!a.second.sha.empty())
                text += "sha256=" + a.second.sha + "\n";
            for (const auto& p : a.second.answers)
                text += p.first + "=" + answerName(p.second) + "\n";
        }
    }
    const Kernel k;
    const std::string path = confFile(user), tmp = path + ".tmp";
    if (!any) {
        fs::Entry e;
        return !fs::stat(path, e) || fs::remove(path);
    }
    fs::mkdir(DIR);
    FILE* f = fs::open(tmp, "w");
    if (!f)
        return false;
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    if (!fs::close(f) || !ok)
        return false;
    fs::remove(path);
    return fs::rename(tmp, path);
}

std::string sha256Of(const std::string& path) {
    const Kernel k; // скрипт уже запускають; прочитати його тут — не доступ застосунку
    FILE* f = fs::open(path, "rb");
    if (!f)
        return "";
    nilka::crypto::Hash h(nilka::crypto::Hash::Sha256);
    char b[1024];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0)
        h.update(b, n);
    fclose(f);
    return h.hex();
}

// Чи чинні відповіді, збережені для версії saved, у скрипта версії now
bool fits(const std::string& saved, const std::string& now) {
    return now == DEV || saved == now;
}

// Під mtx, confs[user] завантажено
bool inDevDir(const std::string& user, const std::string& script) {
    const std::string k = key(script);
    for (const auto& c : confs[user])
        if (starts(c.first, DEV_DIR) && under(k, key(c.first.substr(strlen(DEV_DIR)))))
            return true;
    return false;
}

// Версія скрипта id для user (loadConf — перед цим)
std::string versionOf(const std::string& user, const std::string& id) {
    if (starts(id, PKG))
        return "";
    {
        Guard g(mtx);
        if (inDevDir(user, id))
            return DEV;
    }
    return sha256Of(id);
}

// net.http -> net -> ""
std::string parentName(const std::string& n) {
    const size_t dot = n.rfind('.');
    return dot == std::string::npos ? std::string() : n.substr(0, dot);
}

// Під mtx: найточніша збережена відповідь (net.http, net, далі "*")
Answer savedAnswer(const std::string& user, const std::string& id, const std::string& sha, const std::string& name) {
    auto u = confs.find(user);
    if (u == confs.end())
        return Answer::Ask;
    auto a = u->second.find(id);
    if (a == u->second.end() || !fits(a->second.sha, sha))
        return Answer::Ask; // файл змінився — питати знову
    for (std::string n = name; !n.empty(); n = parentName(n)) {
        auto p = a->second.answers.find(n);
        if (p != a->second.answers.end())
            return p->second;
    }
    auto all = a->second.answers.find("*");
    return all == a->second.answers.end() ? Answer::Ask : all->second;
}

bool covers(const std::vector<Need>& needs, const std::string& name) {
    for (std::string n = name; !n.empty(); n = parentName(n))
        for (const Need& d : needs)
            if (d.name == n)
                return true;
    return false;
}

void addNeeds(std::vector<Need>& out, const std::vector<Need>& more) {
    for (const Need& n : more) {
        bool have = false;
        for (Need& o : out)
            if (o.name == n.name) {
                have = true;
                if (o.reason.empty())
                    o.reason = n.reason;
            }
        if (!have)
            out.push_back(n);
    }
}

std::string packageOf(const std::string& id) {
    return starts(id, PKG) ? id.substr(strlen(PKG)) : std::string();
}

enum class Rule { Allow, Files, Never };

// Під mtx. Чого не вимагає (Allow), що під дозволом files, і чого не можна й з ним (особисте, чуже)
Rule rule(const Running& a, const std::string& path, bool write) {
    if (savedAnswer(a.user, a.id, a.sha, "*") == Answer::Allow)
        return Rule::Allow;
    const std::string p = lower(fs::canonical(shell::resolvePath("/", path))), k = key(path);
    for (const std::string& f : a.files)
        if (k == f)
            return Rule::Allow;
    if (p == "/" || under(p, fs::PROC) || under(p, fs::SYS) || under(p, "/dev"))
        return Rule::Allow;
    for (const std::string& d : a.ownWrite)
        if (under(k, d))
            return Rule::Allow;
    if (!write)
        for (const std::string& d : a.ownRead)
            if (under(k, d))
                return Rule::Allow;
    if (users::servicePath(path))
        return Rule::Never; // дані інших застосунків із сервісами
    if (users::systemPath(path)) { // запис туди вже заборонив users
        // Програми й модулі (/usr, /rom) — вільно; /etc і /var (журнали, користувачі, сервіси) — під дозволом files.
        // Ядро читає їх для застосунку під NoAppTag
        const bool config = under(p, fs::ETC) || under(p, fs::VAR) || under(k, key(fs::ETC)) || under(k, key(fs::VAR)) ||
                            under(k, "/sd/etc") || under(k, "/sd/var") || under(k, "/flash/etc") || under(k, "/flash/var") ||
                            under(k, "/sd/backup") || under(k, "/flash/backup");
        if (write || !config || p == "/etc/hostname" || p == "/etc/timezone")
            return Rule::Allow;
        for (const std::string& d : a.folders)
            if (under(k, d))
                return Rule::Allow;
        return Rule::Files;
    }
    if (under(p, fs::TMP) || under(k, key(fs::TMP)))
        return Rule::Allow;
    const std::string homes = key(fs::HOME);
    if (k == homes)
        return write ? Rule::Never : Rule::Allow;
    if (under(k, key(std::string(fs::FLASH) + "/appdata")))
        return Rule::Never; // дані застосунків, коли /home недоступна
    if (under(k, a.home)) {
        const std::string rel = k.size() > a.home.size() ? k.substr(a.home.size() + 1) : std::string();
        if (!rel.empty() && (rel[0] == '.' || rel.find("/.") != std::string::npos))
            return Rule::Never; // .ssh, .config, .profile, .local...
        if (under(rel, "bin") || under(rel, "appdata"))
            return Rule::Never;
        if (under(rel, "lib"))
            return write ? Rule::Never : Rule::Allow;
        if (write && (rel.empty() || under(rel, "desktop")))
            return Rule::Never;
    }
    for (const std::string& d : a.folders)
        if (under(k, d))
            return Rule::Allow;
    // Чужий код: підмінивши модуль чи скрипт, застосунок діяв би з дозволами іншого
    if (write && (ends(k, ".lua") || ends(k, ".sh") || ends(k, ".link")))
        return Rule::Never;
    return Rule::Files;
}

Running* current() {
    auto it = running.find(os::appTag());
    return it == running.end() ? nullptr : &it->second;
}

Answer stateOf(const Running& a, const std::string& name) {
    const Answer s = savedAnswer(a.user, a.id, a.sha, name);
    if (s != Answer::Ask)
        return s;
    for (std::string n = name; !n.empty(); n = parentName(n)) {
        auto it = a.session.find(n);
        if (it != a.session.end())
            return it->second ? Answer::Allow : Answer::Deny;
    }
    return starts(a.id, PKG) && !covers(a.needs, name) ? Answer::Deny : Answer::Ask;
}

// Скрипти пакета, які запускають окремо: прямо в папці застосунку, /usr/bin
std::vector<std::string> packageScripts(const pkg::Info& i) {
    std::vector<std::string> scripts;
    if (!i.main.empty())
        scripts.push_back(i.main);
    for (const std::string& r : pkg::files(i.name)) {
        if (r.size() < 7 || r[0] != 'f' || !ends(r, ".lua"))
            continue;
        const std::string s = r.substr(2), dir = fs::parent(s);
        if (s != i.main && fs::basename(s) != "install.lua" && (dir == i.appDir || dir == pkg::binDir()))
            scripts.push_back(s);
    }
    return scripts;
}

} // namespace

std::vector<Need> packageNeeds(const std::string& name, std::string* title, std::string* script) {
    std::vector<Need> out;
    pkg::Info i;
    if (!pkg::get(name, i))
        return out;
    if (title)
        *title = i.title.empty() ? i.name : i.title;
    const std::vector<std::string> scripts = packageScripts(i);
    for (const std::string& s : scripts) {
        luart::Manifest m;
        if (luart::readManifest(s, m))
            addNeeds(out, m.permissions);
    }
    if (script && !scripts.empty())
        *script = scripts[0];
    return out;
}

namespace {

bool allowedToEdit(const std::string& user, std::string* err) {
    const char* e = nullptr;
    if (os::appTag())
        e = "apps can't change permissions";
    else if (user == users::SERVICE_USER ? !users::isAdmin() : !users::isRoot() && users::currentName() != user)
        e = "permission denied";
    if (e && err)
        *err = e;
    return !e;
}

} // namespace

const char* answerName(Answer a) {
    return a == Answer::Allow ? "allow" : a == Answer::Deny ? "deny" : "ask";
}

namespace {

struct Builtin {
    const char *name, *title, *icon;
};
const Builtin BUILTIN[] = {
    {"net", "Network", LV_SYMBOL_WIFI},
    {"files", "Files", LV_SYMBOL_DIRECTORY},
    {"wifi", "WiFi scan", LV_SYMBOL_WIFI},
    {"mic", "Microphone", LV_SYMBOL_AUDIO},
    {"ble", "Bluetooth", LV_SYMBOL_BLUETOOTH},
    {"pins", "Pins and ports", LV_SYMBOL_USB},
    {"shell", "Shell commands", LV_SYMBOL_KEYBOARD},
};

const Builtin* builtin(const std::string& base) {
    for (const Builtin& b : BUILTIN)
        if (base == b.name)
            return &b;
    return nullptr;
}

// Дозволи пакетів: скан без mutex (читає файли й облік пакетів), під ним — лише готовий список
std::mutex kindMutex;
std::vector<Kind> packKinds;
uint32_t kindGen = 1, kindSeen = 0; // packagesChanged / для якого стану packKinds
int kindLang = -1;

std::vector<Kind> packageKinds() {
    const int lang = int(ui::language());
    uint32_t gen;
    {
        std::lock_guard<std::mutex> l(kindMutex);
        if (kindSeen == kindGen && kindLang == lang)
            return packKinds;
        gen = kindGen;
    }
    std::vector<Kind> v;
    {
        const Kernel sys;
        for (const pkg::Info& i : pkg::installed())
            for (const std::string& s : packageScripts(i)) {
                luart::Manifest m;
                if (!luart::readManifest(s, m))
                    continue;
                for (const Provide& p : m.provides) {
                    const bool taken = builtin(p.name) || std::any_of(v.begin(), v.end(), [&](const Kind& k) { return k.name == p.name; });
                    if (!taken) // перший перемагає; встановлення конфлікт відхиляє
                        v.push_back({p.name, p.title.empty() ? p.name : p.title, p.icon.empty() ? LV_SYMBOL_LIST : p.icon, i.name});
                }
            }
    }
    std::lock_guard<std::mutex> l(kindMutex);
    packKinds = v;
    kindSeen = gen;
    kindLang = lang;
    return v;
}

} // namespace

std::vector<Kind> kinds() {
    std::vector<Kind> v;
    for (const Builtin& b : BUILTIN)
        v.push_back({b.name, ui::tr(b.title), b.icon, ""});
    for (Kind& k : packageKinds())
        v.push_back(std::move(k));
    return v;
}

bool kind(const std::string& name, Kind* out) {
    const std::string base = name.substr(0, name.find('.'));
    if (const Builtin* b = builtin(base)) {
        if (out)
            *out = {b->name, ui::tr(b->title), b->icon, ""};
        return true;
    }
    for (Kind& k : packageKinds())
        if (base == k.name) {
            if (out)
                *out = std::move(k);
            return true;
        }
    return false;
}

void packagesChanged() {
    std::lock_guard<std::mutex> l(kindMutex);
    kindGen++;
}

std::vector<std::string> providedBy(const std::string& package) {
    std::vector<std::string> v;
    for (const Kind& k : packageKinds())
        if (k.package == package)
            v.push_back(k.name);
    return v;
}

bool canProvide(const std::string& package, const std::string& name, std::string* err) {
    std::string why;
    Kind k;
    if (!wellFormed(name) || name.find('.') != std::string::npos)
        why = "bad permission name '" + name + "'";
    else if (kind(name, &k) && k.package != package)
        why = "permission '" + name + "' already belongs to " + (k.package.empty() ? "the system" : k.package);
    if (!why.empty() && err)
        *err = why;
    return why.empty();
}

bool valid(const std::string& name) {
    return name == "*" || (wellFormed(name) && kind(name));
}

bool wellFormed(const std::string& name) {
    for (char c : name)
        if (!(islower((unsigned char)c) || isdigit((unsigned char)c) || c == '.' || c == '_'))
            return false;
    return !name.empty() && name[0] != '.' && name.back() != '.' && name.find("..") == std::string::npos;
}

std::string idOf(const std::string& script) {
    const std::string p = fs::canonical(shell::resolvePath("/", script));
    if (under(p, fs::ROM))
        return "";
    const std::string k = key(p), apps = key(pkg::appsRoot());
    if (under(k, apps) && k.size() > apps.size()) {
        const std::string rest = k.substr(apps.size() + 1);
        return PKG + rest.substr(0, rest.find('/'));
    }
    if (under(k, key(fs::USR))) { // за справжнім шляхом: /USR/... і /sd/usr/... — той самий файл пакета
        const os::NoAppTag t;
        const std::string o = pkg::owner(p);
        if (!o.empty())
            return PKG + o;
    }
    return p;
}

std::string displayId(const std::string& id) {
    const std::string p = packageOf(id);
    return p.empty() ? id : p;
}

namespace {

// Застосунки зі спільними відповідями. Не під mtx: читає сервіси й облік пакетів
std::set<std::string> commonIds() {
    std::set<std::string> ids;
    for (const std::string& s : svc::commonScripts())
        ids.insert(idOf(s));
    return ids;
}

// Чиї відповіді діють для id, коли застосунок відкрив user
std::string ownerOf(const std::string& user, const std::string& id) {
    return commonIds().count(id) ? std::string(users::SERVICE_USER) : user;
}

} // namespace

int begin(const Start& s) {
    if (users::isRoot())
        return 0;
    const os::NoAppTag sys;
    Running a;
    a.id = idOf(s.script);
    if (a.id.empty())
        return 0;
    a.user = ownerOf(users::currentName(), a.id);
    a.script = fs::canonical(shell::resolvePath("/", s.script));
    a.screen = s.screen;
    a.pid = s.pid;
    const std::string pack = packageOf(a.id);
    luart::Manifest m;
    luart::readManifest(a.script, m);
    a.needs = m.permissions;
    a.title = m.title();
    a.home = key(users::homeOf(users::current()));
    a.ownWrite.push_back(key(luart::appDir(a.script, false)));
    if (!pack.empty()) {
        pkg::Info i;
        if (pkg::get(pack, i) && !i.main.empty() && i.main != a.script) {
            luart::Manifest mm;
            luart::readManifest(i.main, mm);
            addNeeds(a.needs, mm.permissions);
        }
        if (!i.title.empty())
            a.title = i.title;
        const std::string app = pkg::appsRoot() + "/" + pack;
        a.ownWrite.push_back(key(luart::appDir(app + "/" + pack + ".lua", false)));
    } else {
        loadConf(a.user);
        a.sha = versionOf(a.user, a.script);
        const std::string dir = fs::parent(a.script), d = key(dir);
        // Своя папка читається без питань (картинки, модулі), але не вся домашня чи картка, якщо скрипт лежить у корені
        const std::string wide[] = {a.home, a.home + "/bin", a.home + "/lib", a.home + "/desktop", a.home + "/appdata",
                                    key(fs::HOME), key(fs::SD), key(fs::FLASH), "/"};
        if (std::find(std::begin(wide), std::end(wide), d) == std::end(wide)) {
            a.ownRead.push_back(d);
        } else {
            a.ownRead.push_back(key(a.script));
            a.ownRead.push_back(key(dir + "/lang"));
        }
    }
    for (const std::string& f : s.userFiles) {
        fs::Entry e;
        (fs::stat(f, e) && e.dir ? a.folders : a.files).push_back(key(f));
    }
    loadConf(a.user);
    Guard g(mtx);
    const int tag = nextTag++;
    running[tag] = std::move(a);
    return tag;
}

void end(int tag) {
    Guard g(mtx);
    running.erase(tag);
}

std::string title(int tag) {
    Guard g(mtx);
    auto it = running.find(tag);
    return it == running.end() ? "?" : it->second.title;
}

std::string id(int tag) {
    Guard g(mtx);
    auto it = running.find(tag);
    return it == running.end() ? "" : it->second.id;
}

std::string script(int tag) {
    Guard g(mtx);
    auto it = running.find(tag);
    return it == running.end() ? "" : it->second.script;
}

std::string reason(int tag, const std::string& name) {
    Guard g(mtx);
    auto it = running.find(tag);
    if (it != running.end())
        for (std::string n = name; !n.empty(); n = parentName(n))
            for (const Need& d : it->second.needs)
                if (d.name == n)
                    return d.reason;
    return "";
}

bool canAskOnScreen(int tag) {
    Guard g(mtx);
    auto it = running.find(tag);
    return it != running.end() && it->second.screen;
}

bool restricted() {
    return os::appTag() != 0 && !users::isRoot();
}

Answer state(int tag, const std::string& name) {
    if (!tag)
        return Answer::Allow;
    Guard g(mtx);
    auto it = running.find(tag);
    return it == running.end() ? Answer::Deny : stateOf(it->second, name); // застосунок закрито — його фонове не має прав
}

bool declared(int tag, const std::string& name) {
    Guard g(mtx);
    auto it = running.find(tag);
    return it != running.end() && (!starts(it->second.id, PKG) || covers(it->second.needs, name));
}

void answer(int tag, const std::string& name, bool yes, bool remember) {
    const bool admin = users::isAdmin();
    std::string user;
    {
        Guard g(mtx);
        auto it = running.find(tag);
        if (it == running.end())
            return;
        Running& a = it->second;
        a.session[name] = yes;
        if (!remember || (a.user == users::SERVICE_USER && !admin)) // за весь пристрій — лише адміністратор
            return;
        Saved& s = confs[a.user][a.id];
        if (!fits(s.sha, a.sha)) // інша версія файлу — старі відповіді не для неї
            s.answers.clear();
        s.sha = a.sha;
        s.answers[name] = yes ? Answer::Allow : Answer::Deny;
        user = a.user;
    }
    if (!saveConf(user))
        os::log("[perm] can't write %s\n", confFile(user).c_str());
}

bool firstNotice(int tag, const std::string& name) {
    Guard g(mtx);
    auto it = running.find(tag);
    return it != running.end() && it->second.noticed.insert(name).second;
}

bool mayAccess(const std::string& path, bool write) {
    if (!restricted())
        return true;
    Guard g(mtx);
    const Running* a = current();
    if (!a)
        return false;
    const Rule r = rule(*a, path, write);
    return r == Rule::Allow || (r == Rule::Files && stateOf(*a, "files") == Answer::Allow);
}

bool wantsFiles(const std::string& path) {
    if (!restricted())
        return false;
    Guard g(mtx);
    const Running* a = current();
    return a && rule(*a, path, false) == Rule::Files && stateOf(*a, "files") != Answer::Allow;
}

void grant(int tag, const std::string& path, bool folder) {
    if (!tag)
        return;
    const std::string k = key(path);
    Guard g(mtx);
    auto it = running.find(tag);
    if (it != running.end())
        (folder ? it->second.folders : it->second.files).push_back(k);
}

bool ownDir(const std::string& path) {
    if (!restricted())
        return false;
    const std::string k = key(path);
    Guard g(mtx);
    if (const Running* a = current())
        for (const std::string& d : a->ownWrite)
            if (under(k, d))
                return true;
    return false;
}

bool mkdirOwn(const std::string& path) {
    if (!restricted())
        return false;
    const bool common = users::servicePath(path);
    {
        const std::string k = key(path);
        Guard g(mtx);
        const Running* a = current();
        if (!a)
            return false;
        bool on = false;
        for (const std::string& d : a->ownWrite)
            on = on || (d != k && under(d, k) && (common || under(k, a->home)));
        if (!on)
            return false;
    }
    if (common) { // домашня service: туди не можна й людині, яка відкрила застосунок
        const Kernel k;
        return fs::mkdir(path);
    }
    const os::NoAppTag sys;
    return fs::mkdir(path);
}

std::vector<App> list(const std::string& user) {
    const os::NoAppTag sys;
    const std::set<std::string> common = commonIds();
    loadConf(user);
    loadConf(users::SERVICE_USER);
    Conf conf;
    std::map<std::string, std::vector<int>> pids;
    {
        Guard g(mtx);
        for (const auto& c : confs[user])
            if (!starts(c.first, DEV_DIR) && !common.count(c.first) || user == users::SERVICE_USER)
                conf.insert(c);
        for (const auto& c : confs[users::SERVICE_USER])
            if (common.count(c.first))
                conf.insert(c);
        for (const auto& r : running)
            if (r.second.pid && (r.second.user == user || common.count(r.second.id)))
                pids[r.second.id].push_back(r.second.pid);
    }
    std::map<std::string, App> apps;
    auto add = [&](App a, const std::vector<Need>& needs) {
        for (const Need& n : needs)
            if (kind(n.name)) // дозвіл невстановленого пакета — нічого не дає
                a.items.push_back({n.name, n.reason, Answer::Ask, true});
        auto c = conf.find(a.id);
        const bool stale = c != conf.end() && !fits(c->second.sha, versionOf(common.count(a.id) ? std::string(users::SERVICE_USER) : user, a.id));
        if (c != conf.end() && !stale)
            for (const auto& p : c->second.answers) {
                if (!valid(p.first))
                    continue;
                Item* it = nullptr;
                for (Item& i : a.items)
                    if (i.name == p.first)
                        it = &i;
                if (!it) {
                    a.items.push_back({p.first, "", Answer::Ask, false});
                    it = &a.items.back();
                }
                it->answer = p.second;
            }
        if (a.items.empty())
            return;
        a.pids = pids[a.id];
        apps[a.id] = std::move(a);
    };
    for (const pkg::Info& i : pkg::installed()) {
        App a;
        a.id = PKG + i.name;
        const std::vector<Need> n = packageNeeds(i.name, &a.title, &a.script);
        add(std::move(a), n);
    }
    for (const auto& c : conf) {
        if (apps.count(c.first))
            continue;
        App a;
        a.id = c.first;
        a.title = displayId(c.first);
        std::vector<Need> n;
        if (!starts(c.first, PKG)) {
            luart::Manifest m;
            a.script = c.first;
            if (luart::readManifest(c.first, m)) {
                a.title = m.title();
                n = m.permissions;
            }
        }
        add(std::move(a), n);
    }
    std::vector<App> out;
    for (auto& a : apps)
        out.push_back(std::move(a.second));
    std::sort(out.begin(), out.end(), [](const App& a, const App& b) { return lower(a.title) < lower(b.title); });
    return out;
}

bool find(const std::string& user, const std::string& what, App& out) {
    const std::string byPath = what.find('/') == std::string::npos ? std::string(PKG) + packageOf(what) : idOf(what);
    const std::string id = byPath == PKG ? PKG + what : byPath;
    if (id.empty())
        return false;
    for (App& a : list(user))
        if (a.id == id) {
            out = std::move(a);
            return true;
        }
    // Ще нічого не питав і не оголосив — порожній запис, щоб можна було дозволити наперед
    const os::NoAppTag sys;
    out = App{};
    out.id = id;
    const std::string pack = packageOf(id);
    if (!pack.empty()) {
        pkg::Info i;
        if (!pkg::get(pack, i))
            return false;
        out.title = i.title.empty() ? i.name : i.title;
        out.script = i.main;
        return true;
    }
    luart::Manifest m;
    if (!luart::readManifest(id, m))
        return false;
    out.title = m.title();
    out.script = id;
    for (const Need& n : m.permissions)
        if (kind(n.name))
            out.items.push_back({n.name, n.reason, Answer::Ask, true});
    return true;
}

bool set(const std::string& person, const std::string& id, const std::string& name, Answer a, std::string* err) {
    const std::string user = ownerOf(person, id);
    if (!allowedToEdit(user, err))
        return false;
    if (!valid(name)) {
        if (err)
            *err = "unknown permission: " + name;
        return false;
    }
    loadConf(user);
    const std::string sha = versionOf(user, id);
    {
        Guard g(mtx);
        Saved& s = confs[user][id];
        if (!fits(s.sha, sha))
            s.answers.clear();
        s.sha = sha;
        if (a == Answer::Ask)
            s.answers.erase(name);
        else
            s.answers[name] = a;
        for (auto& r : running) // відповідь «до закриття» більше не діє
            if (r.second.user == user && r.second.id == id)
                r.second.session.erase(name);
    }
    if (saveConf(user))
        return true;
    if (err)
        *err = "can't write " + confFile(user);
    return false;
}

bool forget(const std::string& person, const std::string& id, std::string* err) {
    const std::string user = ownerOf(person, id);
    if (!allowedToEdit(user, err))
        return false;
    loadConf(user);
    {
        Guard g(mtx);
        confs[user].erase(id);
        for (auto& r : running)
            if (r.second.user == user && r.second.id == id)
                r.second.session.clear();
    }
    return saveConf(user);
}

void forgetPackage(const std::string& name, const std::vector<std::string>& provided) {
    std::vector<fs::Entry> es;
    {
        const Kernel k;
        fs::list(DIR, es);
    }
    for (const fs::Entry& e : es) {
        if (e.dir || !ends(e.name, ".conf"))
            continue;
        const std::string user = e.name.substr(0, e.name.size() - 5);
        loadConf(user);
        bool had;
        {
            Guard g(mtx);
            had = confs[user].erase(PKG + name) > 0;
            for (const std::string& p : provided) {
                for (auto& a : confs[user])
                    for (auto it = a.second.answers.begin(); it != a.second.answers.end();) {
                        const bool his = it->first.substr(0, it->first.find('.')) == p;
                        had = had || his;
                        it = his ? a.second.answers.erase(it) : std::next(it);
                    }
                for (auto& r : running)
                    r.second.session.erase(p);
            }
        }
        if (had)
            saveConf(user);
    }
}

bool canTrustDir(const std::string& user, const std::string& dir, std::string* err) {
    users::User u;
    const char* e = nullptr;
    const std::string d = fs::canonical(shell::resolvePath("/", dir));
    fs::Entry st;
    if (!users::find(user, u) || u.home.empty()) {
        e = "no such user";
    } else if (!fs::stat(d, st) || !st.dir) {
        e = "no such folder";
    } else {
        // Лише власні підпапки домашньої: сюди інші користувачі й застосунки скриптів не пишуть (rule, users::mayWrite)
        const std::string h = key(u.home), k = key(d);
        const std::string rel = under(k, h) && k.size() > h.size() ? k.substr(h.size() + 1) : std::string();
        if (rel.empty() || rel[0] == '.' || rel.find("/.") != std::string::npos || under(rel, "appdata") || under(rel, "desktop"))
            e = "only a folder inside your home (not appdata, desktop or hidden)";
    }
    if (e && err)
        *err = e;
    return !e;
}

bool trustDir(const std::string& user, const std::string& dir, bool on, std::string* err) {
    if (!allowedToEdit(user, err) || (on && !canTrustDir(user, dir, err)))
        return false;
    const std::string d = fs::canonical(shell::resolvePath("/", dir));
    loadConf(user);
    {
        Guard g(mtx);
        Conf& c = confs[user];
        if (on) {
            c[DEV_DIR + d].answers["trust"] = Answer::Allow;
        } else {
            bool had = false;
            const std::string k = key(d);
            for (auto it = c.begin(); it != c.end();) {
                const bool his = starts(it->first, DEV_DIR) && key(it->first.substr(strlen(DEV_DIR))) == k;
                had = had || his;
                it = his ? c.erase(it) : std::next(it);
            }
            if (!had) {
                if (err)
                    *err = "not a development folder";
                return false;
            }
        }
    }
    if (saveConf(user))
        return true;
    if (err)
        *err = "can't write " + confFile(user);
    return false;
}

std::vector<std::string> trustedDirs(const std::string& user) {
    loadConf(user);
    std::vector<std::string> v;
    Guard g(mtx);
    for (const auto& c : confs[user])
        if (starts(c.first, DEV_DIR))
            v.push_back(c.first.substr(strlen(DEV_DIR)));
    return v;
}

bool trustsDir(const std::string& user, const std::string& dir) {
    const std::string k = key(dir);
    for (const std::string& d : trustedDirs(user))
        if (key(d) == k)
            return true;
    return false;
}

void forgetUser(const std::string& user) {
    {
        Guard g(mtx);
        confs.erase(user);
    }
    const Kernel k;
    fs::remove(confFile(user));
}

} // namespace perm
