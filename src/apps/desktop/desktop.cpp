#include "desktop.h"

#include <ctype.h>

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <string.h>

#include <nilka.h>

#include "apps/filemanager/filemanager.h"
#include "apps/login/login.h"
#include "apps/luarunner/luarunner.h"
#include "apps/terminal/terminalapp.h"
#include "system/memguard.h"
#include "system/dialogs/filepicker.h"
#include "system/lua/manifest.h"
#include "system/appmanager.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/auth.h"
#include "system/dialogs/textinput.h"
#include "system/i18n.h"
#include "system/menuapp.h"
#include "system/notify.h"
#include "system/ui.h"
#include "system/uiopen.h"
#include "system/users.h"

namespace fs = nilka::fs;

namespace {
bool exists(const std::string& p) {
    fs::Entry e;
    return fs::stat(p, e);
}
bool isDir(const std::string& p) {
    fs::Entry e;
    return fs::stat(p, e) && e.dir;
}

// Тека — шлях від кореня стола ("Games/Shooters"); "" — корінь
std::string joinRel(const std::string& rel, const std::string& name) {
    return rel.empty() ? name : rel + "/" + name;
}

// Усі теки стола (будь-якої глибини); за абеткою (батько перед дітьми)
void foldersIn(const std::string& rel, std::vector<std::string>& out) {
    std::vector<std::string> here;
    const std::string d = rel.empty() ? users::desktop() : fs::join(users::desktop(), rel);
    std::vector<fs::Entry> list;
    fs::list(d, list);
    for (const fs::Entry& e : list)
        if (e.dir && e.name[0] != '.' && !fs::isLink(fs::join(d, e.name)))
            here.push_back(e.name);
    std::sort(here.begin(), here.end());
    for (const std::string& n : here) {
        out.push_back(joinRel(rel, n));
        foldersIn(joinRel(rel, n), out);
    }
}

std::vector<std::string> folderPaths() {
    std::vector<std::string> out;
    foldersIn("", out);
    return out;
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// Текст за мовами: частини через sep — "uk=Мережа", "en=Network" (або просто "Network").
// Поточна мова; немає — англійська; немає — fallback. Словник ОС тут ні до чого: переклади — лише в самих файлах
std::string pickText(const std::string& s, char sep, const std::string& fallback) {
    const std::string lang = ui::language() == ui::Lang::Uk ? "uk" : "en";
    std::string en;
    for (size_t at = 0; at <= s.size();) {
        const size_t e = std::min(s.find(sep, at), s.size());
        std::string part = trim(s.substr(at, e - at)), code = "en";
        at = e + 1;
        if (part.size() > 2 && part[2] == '=' && islower((unsigned char)part[0]) && islower((unsigned char)part[1])) {
            code = part.substr(0, 2);
            part = trim(part.substr(3));
        }
        if (part.empty())
            continue;
        if (code == lang && code != "en")
            return part;
        if (code == "en" && en.empty())
            en = part;
    }
    return en.empty() ? fallback : en;
}

constexpr const char* ORDER = ".order"; // імена файлів теки по одному на рядок; "---" — риска, "--- Текст" — підзаголовок
constexpr const char* REST = "*";       // рядок .order: тут — усе, чого в ньому немає, за абеткою
constexpr const char* NAME = ".name";   // назва теки на екрані: рядки "en=...", "uk=..."
constexpr const char* ICON = ".icon";   // іконка теки

bool isSeparator(const std::string& line) {
    return line.rfind("---", 0) == 0 && (line.size() == 3 || line[3] == ' ');
}

// Назва теки: .name у ній (dirs — сама тека й її друга половина), інакше — ім'я папки
std::string folderName(std::initializer_list<std::string> dirs, const std::string& name) {
    for (const std::string& d : dirs) {
        if (d.empty())
            continue;
        if (FILE* f = fs::open(fs::join(d, NAME), "r")) {
            char b[512];
            const size_t n = fread(b, 1, sizeof(b), f);
            fs::close(f);
            return pickText(std::string(b, n), '\n', name);
        }
    }
    return name;
}

// Як показати шлях теки: назви перекладені ("Ігри / Shooters")
std::string folderLabel(const std::string& rel) {
    std::string out;
    size_t s = 0;
    while (s <= rel.size()) {
        const size_t e = rel.find('/', s);
        const std::string part = rel.substr(s, e == std::string::npos ? std::string::npos : e - s);
        const std::string path = rel.substr(0, e);
        out += (out.empty() ? "" : " / ") + folderName({fs::join(users::desktop(), path)}, part);
        if (e == std::string::npos)
            break;
        s = e + 1;
    }
    return out;
}

// Створити свою папку з усіма батьками 
bool mkdirs(const std::string& path) {
    if (isDir(path))
        return true;
    const size_t slash = path.rfind('/');
    if (slash != std::string::npos && slash > 0 && !mkdirs(path.substr(0, slash)))
        return false;
    return fs::mkdir(path);
}

bool validName(const std::string& n) {
    return !n.empty() && n[0] != '.' && n.find('/') == std::string::npos;
}

std::string lower(std::string s) {
    for (char& c : s)
        c = char(tolower((unsigned char)c));
    return s;
}

// Віджет малює сам (є nilka.draw) — картка; інакше рядок. Лише здогад до першого запуску (deskwidgets::known)
bool mentionsDraw(const std::string& path) {
    FILE* f = fs::open(path, "r");
    if (!f)
        return false;
    std::string s;
    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && s.size() < 32768)
        s.append(buf, n);
    fclose(f);
    return s.find("nilka.draw") != std::string::npos;
}

// Копія ярлика (чи ярлик на файл) у dst, ціль — абсолютна; ім'я зайняте — "-2", "-3"... false — не вийшло
bool writeLink(std::string dst, const std::string& from) {
    const bool link = fs::isLink(from);
    const std::string target = link ? fs::readLink(from) : from, args = link ? fs::readLinkArgs(from) : std::string();
    if (target.empty() || !exists(from))
        return false;
    if (!link)
        dst += ".link";
    std::string p = dst;
    for (int n = 2; exists(p); n++) {
        const size_t dot = dst.rfind(".link");
        p = dst.substr(0, dot) + "-" + std::to_string(n) + ".link";
    }
    FILE* f = fs::open(p, "w");
    if (!f)
        return false;
    fprintf(f, "%s\n", target.c_str());
    if (!args.empty())
        fprintf(f, "%s\n", args.c_str());
    return fs::close(f);
}

// Іконка рядка: назва ("eye"), шлях картинки чи символ LVGL
std::string iconName(const std::string& icon) {
    if (const char* s = luart::symbolByName(icon))
        return s;
    return icon;
}

// Іконка теки: рядок 1 файла .icon у ній (назва — "wifi", як @icon, або шлях картинки); немає — папка.
// dirs — сама тека й її друга половина (/usr для /rom, спільний стіл)
std::string folderIcon(std::initializer_list<std::string> dirs, const char* def = LV_SYMBOL_DIRECTORY) {
    for (const std::string& d : dirs) {
        if (d.empty())
            continue;
        if (FILE* f = fs::open(fs::join(d, ICON), "r")) {
            char b[128] = "";
            const bool got = fgets(b, sizeof(b), f) != nullptr;
            fs::close(f);
            std::string s = got ? b : "";
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' '))
                s.pop_back();
            if (!s.empty())
                return iconName(s);
        }
    }
    return def;
}

} // namespace

std::string DesktopApp::dir() {
    return users::desktop();
}

namespace {
std::vector<DesktopApp*>& opened() { // у порядку відкриття — так само, як у стеку
    static std::vector<DesktopApp*> v;
    return v;
}
} // namespace

// Теки, закриті заради пам'яті (sleep): відкриє їх знову AppManager, коли екран під ними (below) стане верхнім
namespace {
struct Parked {
    ui::App* below;
    std::string folder, key;
};
std::vector<Parked>& parked() { // глибші — далі
    static std::vector<Parked> v;
    return v;
}
} // namespace

ui::App* DesktopApp::revive(ui::App* below) {
    auto& v = parked();
    if (!below)
        v.clear();
    if (v.empty() || v.back().below != below)
        return nullptr;
    auto* d = new DesktopApp(v.back().folder);
    d->startKey = v.back().key;
    v.pop_back();
    return d;
}

DesktopApp::DesktopApp(std::string folder) : App("desktop"), folder(std::move(folder)) {
    opened().push_back(this);
    if (NILKA_LITE)
        ui::AppManager::setRevive(revive);
}

std::vector<ui::App*> DesktopApp::reopen() {
    std::vector<std::pair<std::string, std::string>> was; // тека, вибраний пункт; новий стіл сам додається в opened()
    for (DesktopApp* d : opened()) {
        const int i = d->menu ? d->menu->selected() : -1;
        was.push_back({d->folder, d->asleep ? d->startKey : i >= 0 && i < int(d->items.size()) ? d->items[size_t(i)].key : ""});
        for (const Parked& p : parked())
            if (p.below == d)
                was.push_back({p.folder, p.key});
    }
    parked().clear();
    std::vector<ui::App*> out;
    for (const auto& w : was) {
        auto* d = new DesktopApp(w.first);
        d->startKey = w.second;
        d->asleep = NILKA_LITE && out.size() + 1 < was.size(); // пункти тек під верхньою — коли до них повернуться
        out.push_back(d);
    }
    if (out.empty())
        out.push_back(new DesktopApp());
    return out;
}

DesktopApp::~DesktopApp() {
    auto& v = opened();
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
    auto& p = parked();
    p.erase(std::remove_if(p.begin(), p.end(), [this](const Parked& x) { return x.below == this; }), p.end());
    if (timer)
        lv_timer_delete(timer);
    if (sleepTimer)
        lv_timer_delete(sleepTimer);
    if (host)
        host->detach();
}

std::string DesktopApp::here() const {
    return abs() ? folder : folder.empty() ? dir() : fs::join(dir(), folder);
}

// Друга половина теки: для /rom/X — /usr/X (пакети доповнюють вбудоване); інакше — немає ("")
std::string DesktopApp::usrHere() const {
    return folder.rfind("/rom/", 0) == 0 ? "/usr" + folder.substr(4) : std::string();
}

// Тут можна створювати й переставляти своїм файлом (тека за шляхом на /rom — ні)
bool DesktopApp::writableHere() const {
    return !abs() || fs::writable(here());
}

// .order: у самій теці; куди писати не можна — ~/.config/desktop/order/<шлях теки>
std::string DesktopApp::orderFile(bool write) const {
    const std::string own = fs::join(here(), ORDER);
    if (!abs())
        return own;
    users::User u;
    const std::string mine = users::find(users::session(), u) ? u.home + "/.config/desktop/order" + folder : std::string();
    if (mine.empty())
        return own;
    if (write)
        return writableHere() ? own : mine;
    return exists(mine) ? mine : own;
}

// Рядок .order пункту: файл у цій теці — ім'я, деінде (/usr) — повний шлях; вбудоване — ключ
std::string DesktopApp::orderId(const Item& it) const {
    if (it.kind == Kind::Separator)
        return it.key;
    const std::string f = it.kind == Kind::Folder ? it.key : it.file;
    return fs::parent(f) == here() ? fs::basename(f) : f;
}

std::string DesktopApp::title() const {
    return folder.empty() ? login::sessionTitle() : folderName({here(), usrHere()}, fs::basename(folder)); // корінь — хто на екрані
}

void DesktopApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(title().c_str());
    if (!folder.empty())
        menu->setBack([this] { close(); }); // тека: «< Back» першим, як в інших меню
    // Розмір картки: на круглому — на всю ширину кола посередині, на прямокутному — рядок списку
    const ui::Screen& d = display();
    host = std::make_shared<deskwidgets::Host>(
        d.round ? d.w * 72 / 100 : d.w - 32, d.round ? d.h * 34 / 100 : 84,
        [this](const std::string& id) {
            const int i = indexOf(id);
            if (i >= 0)
                menu->setCardImage(i, host->picture(id));
        },
        [this](const std::string& id) { // nilka.tap немає — меню віджета
            if (ui::AppManager::top() == this)
                itemMenu(indexOf(id));
        },
        [this](const std::string& id) { updateRow(id); });
    if (folder == SETTINGS_DIR)
        ui::AppManager::markSettings(this); // жест «налаштування» над Параметрами — повернутись сюди
    if (!asleep)
        rebuild();
    host->start();
    // Ярлик додали чи прибрали, поки стіл на екрані (pkg install з оболонки)
    timer = lv_timer_create([](lv_timer_t* t) {
        auto* self = static_cast<DesktopApp*>(lv_timer_get_user_data(t));
        if (self->seen != users::desktopSerial() && ui::AppManager::top() == self && !self->menu->moving())
            self->rebuild();
        if (NILKA_LITE)
            self->host->start(); // минулого разу могло забракнути пам'яті; нема чого рахувати — нічого не робить
    }, 1000, this);
}

void DesktopApp::onShow() {
    App::onShow();
    menu->setTitle(title().c_str()); // іконку користувача могли змінити
    // Теку прибрали чи перейменували, поки були глибше: лишається порожня з «назад» (закривати тут не можна —
    // посеред анімації показу екран лишився б на місці, а верхнім став би попередній)
    if (sleepTimer)
        lv_timer_delete(sleepTimer);
    sleepTimer = nullptr;
    const bool empty = asleep;
    leaving = asleep = false;
    if (shown++ || empty) // повернулись (могли додати/прибрати ярлики, віджети)
        rebuild();
    host->setActive(true);
}

void DesktopApp::onHide() {
    host->setActive(false); // не видно — не малюємо
    if (NILKA_LITE && leaving && !sleepTimer)
        sleepTimer = lv_timer_create([](lv_timer_t* t) { static_cast<DesktopApp*>(lv_timer_get_user_data(t))->sleep(); }, 350, this); // після анімації
}

void DesktopApp::sleep() {
    lv_timer_delete(sleepTimer);
    sleepTimer = nullptr;
    const uint32_t was = nilka::sys::freeHeap();
    const int sel = menu->selected();
    startKey = sel >= 0 && sel < int(items.size()) ? items[size_t(sel)].key : "";
    menu->clear();
    std::vector<Item>().swap(items);
    signature.clear(); // rebuild — як уперше, з вибором startKey
    asleep = true;
    // Теку закриваємо зовсім: і порожня вона — 5-7 КБ. Корінь — основа стека, а Параметри мусять лишатись у ньому (markSettings)
    ui::App* below = ui::AppManager::below(this);
    if (!folder.empty() && folder != SETTINGS_DIR && std::find(opened().begin(), opened().end(), below) != opened().end()) {
        parked().push_back({below, folder, startKey});
        close();
    }
    nilka::os::log("[mem] desktop %s asleep: RAM %u -> %u KB free\n", folder.c_str(), unsigned(was / 1024), unsigned(nilka::sys::freeHeap() / 1024));
}

int DesktopApp::indexOf(const std::string& widget) const {
    for (size_t i = 0; i < items.size(); i++)
        if (items[i].kind == Kind::Widget && items[i].widget == widget)
            return int(i);
    return -1;
}

std::vector<DesktopApp::Item> DesktopApp::collect() const {
    std::vector<Item> found;
    // Ця тека + друга половина (usrHere); однакова ціль — один раз
    for (bool pub : {false, true}) {
        const std::string d = pub ? usrHere() : here();
        std::vector<fs::Entry> list;
        if (!d.empty())
            fs::list(d, list);
        for (const fs::Entry& e : list) {
            if (e.name[0] == '.')
                continue;
            Item it;
            it.file = it.key = fs::join(d, e.name);
            it.dir = e.dir;
            it.pub = pub || !writableHere(); // чужа тека (/rom): лише переставити або взяти копію ярлика
            it.label = e.name;
            std::string ui; // ярлик "ui:NAME" — вбудований екран
            if (!e.dir && fs::isLink(it.file)) {
                it.key = fs::readLink(it.file);
                ui = uiopen::nameOf(it.key);
                fs::Entry st;
                it.dir = ui.empty() && fs::stat(it.key, st) && st.dir;
                it.label = fs::basename(it.key);
                const std::string args = fs::readLinkArgs(it.file);
                if (!args.empty())
                    it.key += " " + args;
            }
            if (!ui.empty()) {
                if (!uiopen::available(ui))
                    continue;
                it.label = ui::tr(uiopen::title(ui));
                it.icon = uiopen::icon(ui);
                if (std::none_of(found.begin(), found.end(), [&](const Item& x) { return x.key == it.key; }))
                    found.push_back(it);
                continue;
            }
            const std::string target = it.target();
            const bool lua = !it.dir && target.size() > 4 && target.compare(target.size() - 4, 4, ".lua") == 0;
            luart::Manifest m; // @type: застосунок чи віджет — за маніфестом, де б файл не лежав
            if (lua)
                luart::readManifest(target, m);
            if (lua && m.type == "applet")
                continue; // віджет статусбару — не для стола
            if (lua && m.type == "desklet") {
                if (!exists(target))
                    continue; // пакет із віджетом видалено
                it.kind = Kind::Widget;
                it.widget = target; // id для хоста — шлях (на столі може бути будь-який файл)
                it.script = target;
                it.label = m.title();
                it.icon = luart::iconFor(m);
                // Рядок чи полотно — відомо після першого запуску; доти — за текстом (малює сам — є nilka.draw)
                const deskwidgets::Known* k = deskwidgets::known(target);
                if (NILKA_LITE && (k ? !k->row : mentionsDraw(target)))
                    continue; // картки малює Lua весь час — без PSRAM не тримаємо
                if (!NILKA_LITE && (!k || (k->lang != ui::language() && indexOf(target) < 0))) { // старою мовою — лише той, що вже показаний (оновить host)
                    deskwidgets::probe(target);
                    k = deskwidgets::known(target);
                }
                it.row = k ? k->row : !mentionsDraw(target);
                if (k && k->row) {
                    it.slider = k->st.slider;
                    it.hidden = !k->st.visible;
                    if (!k->st.name.empty())
                        it.label = k->st.name;
                    if (!k->st.icon.empty())
                        it.icon = iconName(k->st.icon);
                }
            } else if (it.dir && !fs::isLink(it.file)) { // справжня папка стола — тека (на будь-якому рівні)
                it.kind = Kind::Folder;
                it.icon = folderIcon({fs::join(here(), e.name), usrHere().empty() ? "" : fs::join(usrHere(), e.name)});
                it.key = fs::join(here(), e.name); // свою й спільну однойменні — разом
                it.label = folderName({fs::join(here(), e.name), usrHere().empty() ? "" : fs::join(usrHere(), e.name)}, e.name);
                it.shared = pub || !writableHere() || (!usrHere().empty() && isDir(fs::join(usrHere(), e.name)));
                const auto same = std::find_if(found.begin(), found.end(), [&](const Item& x) { return x.key == it.key; });
                if (same != found.end()) {
                    same->shared = true;
                    continue;
                }
            } else if (it.dir) { // ярлик на теку — теж тека стола (з її файлами); «Параметри» — так. Назва — .name теки, немає — ярлика
                it.label = folderName({it.key}, e.name.substr(0, e.name.size() - 5));
                it.icon = folderIcon({it.key}, it.key == SETTINGS_DIR ? LV_SYMBOL_SETTINGS : LV_SYMBOL_DIRECTORY);
            } else {
                it.icon = FileManagerApp::iconOf(target, false);
                if (lua) { // назва застосунку з @name
                    if (!m.runnable()) // @requires: чого немає на цьому пристрої — не показувати
                        continue;
                    it.label = m.title();
                    it.script = target;
                }
            }
            if (std::any_of(found.begin(), found.end(), [&](const Item& x) { return x.key == it.key; }))
                continue;
            found.push_back(it);
        }
    }
    // Звичайний порядок: віджети, ярлики за назвою, вбудоване
    std::stable_sort(found.begin(), found.end(), [](const Item& a, const Item& b) {
        if (a.kind != b.kind)
            return a.kind < b.kind;
        return lower(a.label) < lower(b.label);
    });
    // Переставлене руками — як поклали; нове — за останнім свого роду (або попереднього)
    const std::vector<std::string> keys = readOrder();
    if (keys.empty())
        return found;
    std::vector<Item> out;
    int rest = -1; // куди стане решта ("*")
    for (size_t line = 0; line < keys.size(); line++) {
        const std::string& k = keys[line];
        if (k == REST) {
            rest = int(out.size());
            continue;
        }
        if (isSeparator(k)) {
            Item s;
            s.kind = Kind::Separator;
            s.key = k;
            s.line = int(line);
            s.label = pickText(k.substr(3), '|', "");
            out.push_back(s);
            continue;
        }
        const auto it = std::find_if(found.begin(), found.end(), [&](const Item& x) { return orderId(x) == k; });
        if (it != found.end()) {
            out.push_back(*it);
            found.erase(it);
        }
    }
    if (rest >= 0) {
        std::stable_sort(found.begin(), found.end(), [](const Item& a, const Item& b) {
            return lower(a.label) < lower(b.label);
        });
        for (Item& it : found)
            it.rest = true;
        out.insert(out.begin() + rest, found.begin(), found.end());
        return out;
    }
    for (const Item& it : found) {
        size_t at = 0;
        for (size_t i = 0; i < out.size(); i++)
            if (out[i].kind != Kind::Separator && out[i].kind <= it.kind)
                at = i + 1;
        out.insert(out.begin() + long(at), it);
    }
    return out;
}

std::vector<std::string> DesktopApp::readOrder() const {
    std::vector<std::string> out;
    if (FILE* f = fs::open(orderFile(false), "r")) {
        char b[512];
        while (fgets(b, sizeof(b), f)) {
            std::string k = b;
            while (!k.empty() && (k.back() == '\n' || k.back() == '\r'))
                k.pop_back();
            if (!k.empty())
                out.push_back(k);
        }
        fs::close(f);
    }
    return out;
}

// Мова змінилась: підписи — на місці, вибір лишається; рядки-віджети перезапустить host (у своєму таску, і коли стіл не видно)
bool DesktopApp::onLanguage() {
    menu->setTitle(title().c_str());
    menu->retranslate();
    rebuild(true);
    host->restart();
    return true;
}

void DesktopApp::rebuild(bool force) {
    seen = users::desktopSerial();
    std::vector<Item> now = collect();
    std::string sign;
    for (const Item& it : now)
        sign += it.file + "\t" + it.key + "\t" + it.label + "\t" + it.icon + "\t" + it.script + (it.row ? "\tr" : "") + (it.slider ? "s" : "") +
                (it.hidden ? "h" : "") + "\n";
    if (!force && sign == signature)
        return; // повернулись, а все на місці — не перебудовувати
    const bool first = signature.empty();
    asleep = false;
    signature = sign;
    const int sel = menu->selected();
    const std::string at = first ? startKey : sel >= 0 && sel < int(items.size()) ? items[size_t(sel)].key : "";
    menu->clear();
    items.clear();
    std::vector<luart::WidgetInfo> used;
    for (Item& it : now) { // сховані рядки — лише в хості (visible() може змінитись)
        if (it.kind == Kind::Widget) {
            luart::WidgetInfo w;
            w.id = it.widget;
            w.path = it.script;
            w.name = it.label;
            used.push_back(w);
        }
        if (!it.hidden)
            items.push_back(std::move(it));
    }
    // Роздільник, після якого нічого не видно, і риска на початку — зайві (у .order лишаються — saveOrder)
    for (size_t i = items.size(); i-- > 0;)
        if (items[i].kind == Kind::Separator &&
            (i + 1 == items.size() || items[i + 1].kind == Kind::Separator || (i == 0 && items[i].label.empty())))
            items.erase(items.begin() + long(i));
    for (size_t i = 0; i < items.size(); i++) {
        const Item& it = items[i];
        if (it.kind == Kind::Separator) {
            menu->addSeparator(it.label.c_str());
            continue;
        }
        const std::string id = it.widget;
        const deskwidgets::Known* k = it.kind == Kind::Widget ? deskwidgets::known(it.script) : nullptr;
        if (it.kind == Kind::Widget && it.row && it.slider && k) {
            ui::SliderSpec sp;
            sp.min = k->st.min;
            sp.max = k->st.max;
            sp.step = k->st.step;
            sp.value = k->st.val;
            sp.unit = k->st.unit;
            menu->addSlider(it.icon.c_str(), it.label.c_str(), sp, [this, id](int v) { host->change(id, v); });
        } else if (it.kind == Kind::Widget && it.row) {
            const std::string text = k && !k->st.value.empty() ? it.label + "\t" + k->st.value : it.label;
            menu->add(it.icon.c_str(), text.c_str(), [this, i] { activate(int(i)); });
        } else if (it.kind == Kind::Widget) {
            menu->addCard(it.label.c_str(), host->w, host->h, [this, id] { host->tap(id); });
        } else {
            menu->add(it.icon.c_str(), it.label.c_str(), [this, i] { activate(int(i)); });
        }
    }
    host->setWidgets(used);
    for (size_t i = 0; i < items.size(); i++)
        if (items[i].kind == Kind::Widget && !items[i].row)
            menu->setCardImage(int(i), host->picture(items[i].widget));
    int to = sel < 0 && !folder.empty() && !first ? -1 : std::min(std::max(sel, 0), int(items.size()) - 1); // -1 — на «назад»
    for (size_t i = 0; i < items.size(); i++)
        if (items[i].key == at)
            to = int(i);
    while (to >= 0 && to + 1 < int(items.size()) && items[size_t(to)].kind == Kind::Separator) // тека з підзаголовком угорі — перший пункт, не «назад»
        to++;
    menu->select(to, false);
}

// Під ui::Lock (з таску віджетів): будова змінилась — перебудувати, інакше — підписи й значення на місці
void DesktopApp::updateRow(const std::string& widget) {
    const deskwidgets::Known* k = deskwidgets::known(widget);
    if (!k || asleep)
        return;
    const int i = indexOf(widget);
    const bool shape = i < 0 ? (k->row && k->st.visible) // схований з'явився
                             : items[size_t(i)].row != k->row || (k->row && (!k->st.visible || items[size_t(i)].slider != k->st.slider));
    if (shape) {
        if (!menu->moving() && !menu->editing())
            rebuild();
        return;
    }
    if (i < 0 || !k->row)
        return;
    Item& it = items[size_t(i)];
    if (!k->st.name.empty())
        it.label = k->st.name;
    if (!k->st.icon.empty() && iconName(k->st.icon) != it.icon) {
        it.icon = iconName(k->st.icon);
        menu->setIcon(i, it.icon.c_str());
    }
    if (it.slider) {
        if (!menu->editing())
            menu->setSliderValue(i, k->st.val);
        return;
    }
    const std::string text = k->st.value.empty() ? it.label : it.label + "\t" + k->st.value;
    menu->setText(i, text.c_str());
}

void DesktopApp::activate(int i) {
    leaving = true;
    const Item& it = items[size_t(i)];
    if (it.kind == Kind::Widget && it.row) { // рядок: open() — окремим запуском скрипта (потім стіл перерахує значення)
        const deskwidgets::Known* k = deskwidgets::known(it.script);
        if (k && k->st.open) {
            // Лише для вбудованих: шлях каже скрипт рядка, а запуск — без його дозволів
            const bool direct = k->st.launch.rfind("/rom/apps/", 0) == 0 && it.script.rfind("/rom/share/", 0) == 0;
            LuaRunnerApp::launch(direct ? k->st.launch : it.script);
            host->refreshSoon(it.widget); // перемикач без екрана — стіл не ховається, onShow не буде
        }
        return;
    }
    if (it.kind == Kind::Folder || it.dir) {
        // Теку могли прибрати з консолі, а стіл ще не перебудувався
        const std::string rel = it.kind == Kind::Folder ? joinRel(folder, fs::basename(it.key)) : it.target();
        const bool there = rel[0] == '/' ? isDir(rel) || (rel.rfind("/rom/", 0) == 0 && isDir("/usr" + rel.substr(4)))
                                         : isDir(fs::join(dir(), rel));
        if (!there) {
            ui::notify(std::string(ui::tr("Not found")) + ": " + it.label);
            rebuild();
            return;
        }
        if (!memguard::enough(memguard::Kind::Screen, rel)) {
            ui::notify(ui::tr("Out of memory"));
            return;
        }
        ui::AppManager::open(new DesktopApp(rel));
    }
    else if (!FileManagerApp::openPath(it.file)) {
        // Стіл змінили з консолі (прибрали ~/desktop чи ярлик): перебудувати й відкрити той самий пункт з нового місця
        const std::string key = it.key, target = it.target();
        if (!exists(it.file)) {
            rebuild(); // it більше не дійсний
            for (const Item& n : items)
                if (n.key == key && exists(n.file) && FileManagerApp::openPath(n.file))
                    return;
        }
        ui::notify(std::string(ui::tr("Not found")) + ": " + target);
    }
}

// Довгий тап / Start: Налаштування, Скинути стан, Стерти дані (Lua); Перенести, Прибрати; --- ; Деталі
// Унизу будь-якого меню стола (і саме, з «назад» чи порожнього місця): Нова тека, Додати віджет — сюди
void DesktopApp::addHereItems(ui::MenuApp* a) {
    auto then = [a](std::function<void()> fn) {
        return [a, fn] {
            ui::post([a, fn] {
                a->close();
                fn();
            });
        };
    };
    if (!writableHere())
        return;
    a->add(LV_SYMBOL_PLUS, ui::tr("New folder"), then([this] { newFolder(); }));
    if (folder.empty()) // корінь: прибрати свій стіл — знову типовий
        a->add(LV_SYMBOL_REFRESH, ui::tr("Reset desktop"), then([this] {
            ui::ask(ui::tr("Reset desktop?"), ui::tr("Your shortcuts and folders will be deleted"), [this](bool yes) {
                if (!yes)
                    return;
                users::resetDesktop();
                rebuild(true);
            }, false);
        }));
    a->add(LV_SYMBOL_PLUS, ui::tr("Add..."), then([this] { addWidget(); }));
}

// Меню змін (пункту чи теки): стіл ще типовий (/rom/share/desktop) — спершу свою копію, і пункти — вже з неї
void DesktopApp::makeOwn() {
    if (abs() || users::hasOwnDesktop() || !fs::mounted(fs::HOME))
        return;
    users::desktop(true);
    users::desktopChanged();
    rebuild(true);
}

void DesktopApp::itemMenu(int i) {
    leaving = false;
    makeOwn();
    if (i < 0 || i >= int(items.size())) { // «назад» у теці — лише загальне
        auto* a = new ui::MenuApp(title());
        addHereItems(a);
        ui::AppManager::open(a);
        return;
    }
    const Item it = items[size_t(i)];
    auto* a = new ui::MenuApp(it.label);
    // Закрити це меню і потім зробити fn (fn може відкривати свої екрани)
    auto then = [a](std::function<void()> fn) {
        return [a, fn] {
            ui::post([a, fn] {
                a->close();
                fn();
            });
        };
    };
    if (it.kind == Kind::Folder) {
        a->add(LV_SYMBOL_SHUFFLE, ui::tr("Move"), then([this, key = it.key] { moveItem(key); }));
        if (!it.shared) { // теку з /rom чи /usr не перенести в іншу, не перейменувати й не прибрати
            a->add(LV_SYMBOL_DIRECTORY, ui::tr("To folder"), then([this, it] { toFolder(it); }));
            a->add(LV_SYMBOL_EDIT, ui::tr("Rename"), then([this, it] { renameFolder(it); }));
            a->add(LV_SYMBOL_TRASH, ui::tr("Remove"), then([this, it] { removeFolder(it); }));
        }
        a->separator();
        addHereItems(a);
        ui::AppManager::open(a);
        return;
    }
    const std::string t = it.script, title = it.label;
    if (!t.empty()) {
        luart::Manifest m;
        luart::readManifest(t, m);
        if (!m.config.empty())
            a->add(LV_SYMBOL_SETTINGS, ui::tr("Settings"), [a, t] {
                ui::post([a, t] {
                    a->close();
                    LuaRunnerApp::appInfo("settings", t);
                });
            });
        if (it.kind != Kind::Widget) {
            a->add(LV_SYMBOL_REFRESH, ui::tr("Reset state"), [t, title] { LuaRunnerApp::appInfo("reset", t, title); });
            a->add(LV_SYMBOL_CLOSE, ui::tr("Clear data"), [t, title] { LuaRunnerApp::appInfo("clear", t, title); });
        }
    }
    a->add(LV_SYMBOL_SHUFFLE, ui::tr("Move"), then([this, key = it.key] { moveItem(key); }));
    a->add(LV_SYMBOL_DIRECTORY, ui::tr("To folder"), then([this, it] { toFolder(it); }));
    if (fs::writable(fs::parent(it.file))) // з /rom — ні
        a->add(LV_SYMBOL_TRASH, ui::tr("Remove"), [this, a, it] {
            ui::post([this, a, it] {
                a->close();
                askRemove(it);
            });
        });
    if (!t.empty()) {
        a->separator();
        if (t.compare(0, 5, "/rom/") != 0)
            a->add(LV_SYMBOL_OK, ui::tr("Permissions"), [t] { LuaRunnerApp::launch("/rom/apps/permissions/permissions.lua", {t}); });
        a->add(LV_SYMBOL_LIST, ui::tr("Details"), [t] { LuaRunnerApp::appInfo("details", t); });
    }
    a->separator();
    addHereItems(a);
    ui::AppManager::open(a);
}

void DesktopApp::moveItem(const std::string& key) {
    int i = 0;
    while (i < int(items.size()) && items[size_t(i)].key != key)
        i++;
    if (i == int(items.size()))
        return;
    menu->startMove(i, [this](int from, int to) {
        if (from < int(items.size()))
            items[size_t(from)].rest = false; // поклали руками — тепер має своє місце
        if (from < int(items.size()) && to < int(items.size()))
            std::swap(items[size_t(from)], items[size_t(to)]);
    }, [this] {
        saveOrder();
        ui::post([this] { rebuild(true); }); // колбеки пунктів пам'ятають номер
    });
}

// .order — у своїй папці (тека пакетів могла бути лише спільною: тоді своя з'являється тут)
void DesktopApp::saveOrder() {
    if (!abs()) // Параметри й інші теки за шляхом стола не змінюють
        users::desktop(true);
    if (!folder.empty() && !abs())
        fs::mkdir(here());
    std::vector<std::pair<std::string, int>> ids; // рядок і, для роздільника, його номер у старому .order (однакові "---")
    // Решта ("*"): стоїть разом — лишається одним рядком "*"; поклали щось усередину — поіменно, а "*" (для нових) — після неї
    int first = -1, last = -1;
    for (int i = 0; i < int(items.size()); i++)
        if (items[size_t(i)].rest) {
            first = first < 0 ? i : first;
            last = i;
        }
    const bool whole = first >= 0 && std::all_of(items.begin() + first, items.begin() + last + 1, [](const Item& x) { return x.rest; });
    for (int i = 0; i < int(items.size()); i++) {
        const Item& it = items[size_t(i)];
        if (!it.rest || !whole)
            ids.push_back({orderId(it), it.line});
        if (i == last)
            ids.push_back({REST, -1});
    }
    // Чого зараз не видно (сховані рядки, їхні роздільники), — лишити за тим самим сусідом
    size_t at = 0;
    const std::vector<std::string> old = readOrder();
    for (size_t n = 0; n < old.size(); n++) {
        const std::string& k = old[n];
        const std::pair<std::string, int> id{k, isSeparator(k) ? int(n) : -1};
        const auto now = std::find(ids.begin(), ids.end(), id);
        if (now != ids.end())
            at = size_t(now - ids.begin()) + 1;
        else if (k == REST || isSeparator(k) || exists(k[0] == '/' ? k : fs::join(here(), k)))
            ids.insert(ids.begin() + long(at++), id);
    }
    const std::string p = orderFile(true);
    mkdirs(fs::parent(p));
    if (FILE* f = fs::open(p, "w")) {
        for (const auto& id : ids)
            fprintf(f, "%s\n", id.first.c_str());
        fs::close(f);
    }
}

bool DesktopApp::onEvent(const nilka::Event& e) {
    if (!menu->moving() && e.action == nilka::Action::Menu) { // на «назад» (тека) — лише загальне
        itemMenu(menu->selected());
        return true;
    }
    return menu->handle(e);
}

void DesktopApp::askRemove(const Item& it) {
    if (it.pub && !users::sessionAdmin()) { // не своє (/usr) — з паролем root
        ui::requireAdmin([this, it] { removeNow(it); });
        return;
    }
    removeNow(it);
}

void DesktopApp::removeNow(const Item& it) {
    const bool link = fs::isLink(it.file);
    if (it.kind == Kind::Widget) { // повернути — один тап у «Віджетах», питати ні до чого
        fs::remove(it.file);
        rebuild();
        return;
    }
    // Ярлик — просто прибрати; справжній файл у папці робочого столу — це видалення файлу
    ui::ask(ui::tr(link ? "Remove from desktop?" : "Delete file?"), it.label, [this, file = it.file](bool yes) {
        if (yes)
            fs::removeAll(file);
        rebuild();
    }, false);
}

// ---------------------------------------------------------------- теки

void DesktopApp::toFolder(const Item& it) {
    // Тека не йде сама в себе чи в свою підтеку
    const std::string self = it.kind == Kind::Folder ? joinRel(folder, fs::basename(it.key)) : std::string();
    auto* a = new ui::MenuApp(ui::tr("To folder"));
    if (!folder.empty()) // корінь стола — першим
        a->add(LV_SYMBOL_HOME, ui::tr("Desktop"), [this, a, it] {
            ui::post([this, a, it] {
                a->close();
                moveInto(it, "");
            });
        });
    for (const std::string& rel : folderPaths()) {
        if (rel == folder || (!self.empty() && (rel == self || rel.rfind(self + "/", 0) == 0)))
            continue;
        a->add(LV_SYMBOL_DIRECTORY, folderLabel(rel).c_str(), [this, a, it, rel] {
            ui::post([this, a, it, rel] {
                a->close();
                moveInto(it, rel);
            });
        });
    }
    a->add(LV_SYMBOL_PLUS, ui::tr("New folder"), [this, a, it] {
        ui::post([this, a, it] {
            a->close();
            newFolder([this, it](const std::string& rel) { moveInto(it, rel); });
        });
    });
    ui::AppManager::open(a);
}

// Нова тека тут (у поточній); done(шлях) — після створення, інакше просто показати
void DesktopApp::newFolder(std::function<void(const std::string&)> done) {
    ui::AppManager::open(new ui::TextInput(ui::tr("New folder"), "", ui::TextInput::Text, [this, done](const std::string& n) {
        const std::string to = fs::join(here(), n);
        if (!validName(n) || (exists(to) && !isDir(to)))
            return ui::notify(ui::tr("Invalid name"));
        users::desktop(true);
        if (!mkdirs(to))
            return ui::notify(ui::tr("Failed"));
        users::desktopChanged();
        if (done)
            done(joinRel(folder, n));
        else
            rebuild();
    }));
}

// Віджет сюди: список наявних; тап — додати ярлик у цю теку (уже тут — прибрати)
void DesktopApp::addWidget() {
    // Що можна покласти сюди: віджети (share/desklets), вбудовані екрани (ui:NAME), Параметри, застосунки пакетів.
    // Уже тут — позначено; тап по ньому — прибрати
    struct Choice {
        std::string icon, name, target, file; // file — ім'я ярлика ("" — від цілі)
    };
    std::vector<std::pair<const char*, std::vector<Choice>>> groups;
    std::vector<Choice> ws, sys, apps;
    for (const luart::WidgetInfo& w : luart::listWidgets(deskwidgets::KIND))
        ws.push_back({LV_SYMBOL_IMAGE, w.name, w.path, ""});
    for (const char* n : {"files", "terminal", "usbdrive"})
        if (uiopen::available(n))
            sys.push_back({uiopen::icon(n), ui::tr(uiopen::title(n)), std::string(uiopen::PREFIX) + n, std::string(uiopen::title(n)) + ".link"});
    sys.push_back({LV_SYMBOL_SETTINGS, folderName({SETTINGS_DIR}, "Settings"), SETTINGS_DIR, "Settings.link"});
    std::vector<fs::Entry> list;
    fs::list(std::string(fs::USR) + "/apps", list);
    for (const fs::Entry& e : list) {
        const std::string p = std::string(fs::USR) + "/apps/" + e.name + "/" + e.name + ".lua";
        luart::Manifest m;
        if (e.dir && exists(p) && luart::readManifest(p, m) && m.isApp() && m.runnable())
            apps.push_back({luart::iconFor(m), m.title(), p, ""});
    }
    std::sort(apps.begin(), apps.end(), [](const Choice& x, const Choice& y) { return lower(x.name) < lower(y.name); });
    groups = {{"Widgets", ws}, {"Apps", apps}, {"Link", {}}, {"System", sys}};
    auto* a = new ui::MenuApp(ui::tr("Add..."));
    // Ярлик на будь-який файл чи папку (папка — відкриється як тека стола)
    auto addLink = [this](const std::string& target) {
        if (target.empty())
            return;
        users::desktop(true);
        if (!mkdirs(here()) || fs::makeLink(here(), target).empty())
            return ui::notify(ui::tr("Failed"));
        users::desktopChanged();
        rebuild();
    };
    for (const auto& g : groups) {
        if (!strcmp(g.first, "Link")) {
            a->separator(ui::tr("Link"));
            a->add(LV_SYMBOL_FILE, ui::tr("File..."), [a, addLink] {
                ui::post([a, addLink] {
                    a->close();
                    ui::pickFile(ui::tr("File"), "", {}, addLink, "desktop");
                });
            });
            a->add(LV_SYMBOL_DIRECTORY, ui::tr("Folder..."), [a, addLink] {
                ui::post([a, addLink] {
                    a->close();
                    ui::pickFolder(ui::tr("Folder"), "", addLink, "desktop");
                });
            });
            continue;
        }
        if (g.second.empty())
            continue;
        a->separator(ui::tr(g.first));
        for (const Choice& c : g.second) {
            int at = -1; // уже тут: той самий ключ (ціль)
            for (size_t i = 0; i < items.size(); i++)
                if (items[i].key == c.target)
                    at = int(i);
            const std::string key = c.target;
            a->add(at >= 0 ? LV_SYMBOL_OK : c.icon.c_str(), c.name.c_str(), [this, a, c, key, at] {
                ui::post([this, a, c, key, at] {
                    a->close();
                    if (at >= 0) {
                        for (const Item& it : items)
                            if (it.key == key)
                                return askRemove(it);
                        return;
                    }
                    users::desktop(true);
                    if (!mkdirs(here()))
                        return ui::notify(ui::tr("Failed"));
                    bool ok;
                    if (c.file.empty()) {
                        ok = !fs::makeLink(here(), c.target).empty();
                    } else {
                        std::string p = fs::join(here(), c.file);
                        for (int n = 2; exists(p); n++)
                            p = fs::join(here(), c.file.substr(0, c.file.size() - 5) + "-" + std::to_string(n) + ".link");
                        FILE* f = fs::open(p, "w");
                        ok = f && fprintf(f, "%s\n", c.target.c_str()) > 0;
                        ok = f && fs::close(f) && ok;
                    }
                    if (!ok)
                        return ui::notify(ui::tr("Failed"));
                    users::desktopChanged();
                    rebuild();
                });
            });
        }
    }
    ui::AppManager::open(a);
}

// Ярлик з чужої теки (/rom, /usr) — копія на ту саму ціль; свій — переносимо
void DesktopApp::moveInto(const Item& it, const std::string& folderTo) {
    users::desktop(true);
    const std::string to = folderTo.empty() ? dir() : fs::join(dir(), folderTo);
    if (!mkdirs(to))
        return ui::notify(ui::tr("Failed"));
    bool ok;
    if (it.kind == Kind::Folder) { // своя тека (спільної частини немає — collect/itemMenu)
        const std::string dst = fs::join(to, fs::basename(it.key));
        if (exists(dst))
            return ui::notify(ui::tr("Already exists"));
        ok = fs::rename(it.key, dst);
    } else if (it.pub) {
        ok = writeLink(fs::join(to, fs::basename(it.file)), it.file);
    } else if (fs::isLink(it.file)) { // ярлик — новий з абсолютною ціллю (відносна від нового місця вела б не туди)
        ok = writeLink(fs::join(to, fs::basename(it.file)), it.file);
        if (ok)
            fs::remove(it.file);
    } else {
        const std::string dst = fs::join(to, fs::basename(it.file));
        if (exists(dst))
            return ui::notify(ui::tr("Already exists"));
        ok = fs::rename(it.file, dst);
    }
    if (!ok)
        return ui::notify(ui::tr("Failed"));
    users::desktopChanged();
    rebuild();
}

void DesktopApp::renameFolder(const Item& it) {
    const std::string name = fs::basename(it.key);
    ui::AppManager::open(new ui::TextInput(ui::tr("Rename"), name, ui::TextInput::Text, [this, it, name](const std::string& n) {
        if (n == name)
            return;
        const std::string to = fs::join(here(), n);
        if (!validName(n))
            return ui::notify(ui::tr("Invalid name"));
        if (exists(to))
            return ui::notify(ui::tr("Already exists"));
        if (!fs::rename(it.key, to))
            return ui::notify(ui::tr("Failed"));
        fs::remove(fs::join(to, NAME)); // тепер назва — та, що ввели
        // У .order ключ — шлях: перейменувати й там, щоб тека лишилась на своєму місці
        for (Item& x : items)
            if (x.key == it.key)
                x.key = to;
        saveOrder();
        users::desktopChanged();
        rebuild();
    }));
}

// Прибрати теку: її вміст — назад на стіл (зайняте ім'я лишається в теці, і тоді теку не видаляємо)
void DesktopApp::removeFolder(const Item& it) {
    ui::ask(ui::tr("Remove folder?"), ui::tr(folder.empty() ? "Its items will return to the desktop" : "Its items will move up a level"), [this, it](bool yes) {
        if (!yes)
            return;
        std::vector<fs::Entry> list;
        fs::list(it.key, list);
        bool left = false;
        for (const fs::Entry& e : list) {
            const std::string from = fs::join(it.key, e.name);
            if (e.name == ORDER || e.name == NAME || e.name == ICON)
                continue;
            const std::string to = fs::join(here(), e.name);
            if (exists(to) || !fs::rename(from, to))
                left = true;
        }
        if (left)
            ui::notify(ui::tr("Some items are already on the desktop"));
        else
            fs::removeAll(it.key); // лишились хіба .order, .name, .icon
        users::desktopChanged();
        rebuild();
    }, false);
}
