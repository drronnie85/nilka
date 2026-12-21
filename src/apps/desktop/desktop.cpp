#include "desktop.h"

#include <ctype.h>

#include <algorithm>
#include <functional>

#include <nilka.h>

#include "apps/filemanager/filemanager.h"
#include "apps/login/login.h"
#include "apps/luarunner/luarunner.h"
#include "apps/terminal/terminalapp.h"
#include "system/lua/manifest.h"
#include "system/appmanager.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/auth.h"
#include "system/dialogs/textinput.h"
#include "system/i18n.h"
#include "system/menuapp.h"
#include "system/notify.h"
#include "system/ui.h"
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

// Ключ пункту: ціль ярлика з аргументами або сам файл (як Item::key)
std::string keyOf(const std::string& file) {
    if (!fs::isLink(file))
        return file;
    std::string k = fs::readLink(file);
    const std::string args = fs::readLinkArgs(file);
    return args.empty() ? k : k + " " + args;
}

// Ключі всіх ярликів у папці
std::vector<std::string> keysIn(const std::string& d) {
    std::vector<std::string> out;
    std::vector<fs::Entry> list;
    fs::list(d, list);
    for (const fs::Entry& e : list)
        if (e.name[0] != '.' && !e.dir)
            out.push_back(keyOf(fs::join(d, e.name)));
    return out;
}

// Тека — шлях від кореня стола ("Games/Shooters"); "" — корінь
std::string joinRel(const std::string& rel, const std::string& name) {
    return rel.empty() ? name : rel + "/" + name;
}

// Усі теки (будь-якої глибини) свого й спільного столу, однакові шляхи — раз; за абеткою (батько перед дітьми)
void foldersIn(const std::string& rel, std::vector<std::string>& out) {
    std::vector<std::string> here;
    for (const std::string& root : {users::dataDir("desktop"), users::publicDesktop()}) {
        const std::string d = rel.empty() ? root : fs::join(root, rel);
        std::vector<fs::Entry> list;
        fs::list(d, list);
        for (const fs::Entry& e : list)
            if (e.dir && e.name[0] != '.' && !fs::isLink(fs::join(d, e.name)) && std::find(here.begin(), here.end(), e.name) == here.end())
                here.push_back(e.name);
    }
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

// Як показати шлях теки: назви перекладені ("Ігри / Shooters")
std::string folderLabel(const std::string& rel) {
    std::string out;
    size_t s = 0;
    while (s <= rel.size()) {
        const size_t e = rel.find('/', s);
        const std::string part = rel.substr(s, e == std::string::npos ? std::string::npos : e - s);
        out += (out.empty() ? "" : " / ") + std::string(ui::tr(part.c_str()));
        if (e == std::string::npos)
            break;
        s = e + 1;
    }
    return out;
}

// Створити свою папку з усіма батьками (тека могла бути лише спільною)
bool mkdirs(const std::string& path) {
    if (isDir(path))
        return true;
    const size_t slash = path.rfind('/');
    if (slash != std::string::npos && slash > 0 && !mkdirs(path.substr(0, slash)))
        return false;
    return fs::mkdir(path);
}

// Ключі всіх своїх ярликів (стіл і теки): спільний з таким ключем ховається — свій показано там, куди його поклали
std::vector<std::string> personalKeys() {
    const std::string d = users::dataDir("desktop");
    std::vector<std::string> out = keysIn(d);
    for (const std::string& rel : folderPaths()) {
        const std::vector<std::string> k = keysIn(fs::join(d, rel));
        out.insert(out.end(), k.begin(), k.end());
    }
    return out;
}

bool validName(const std::string& n) {
    return !n.empty() && n[0] != '.' && n.find('/') == std::string::npos;
}

std::string lower(std::string s) {
    for (char& c : s)
        c = char(tolower((unsigned char)c));
    return s;
}

// Те, що на робочому столі є завжди. Ключ — для порядку (.order), поруч зі шляхами ярликів
struct Builtin {
    const char* key;
    const char* icon;
    const char* name;
    void (*open)();
};
const Builtin BUILTINS[] = {
    {"files", LV_SYMBOL_DIRECTORY, "Files", [] { ui::AppManager::open(new FileManagerApp()); }},
    {"terminal", LV_SYMBOL_KEYBOARD, "Terminal", [] { ui::AppManager::open(new TerminalApp()); }},
    {"settings", LV_SYMBOL_SETTINGS, "Settings", [] { LuaRunnerApp::launch("/rom/apps/settings/settings.lua"); }}, // останній
};

constexpr const char* DEFAULT_WIDGET = "/rom/share/widgets/clock.lua";
constexpr const char* ORDER = ".order"; // ключі пунктів по одному на рядок

// Ярлик на віджет — картка: .../share/widgets/NAME.lua або .../NAME/NAME.lua -> NAME
std::string widgetId(const std::string& target) {
    if (target.find(std::string("/share/") + deskwidgets::KIND + "/") == std::string::npos)
        return "";
    const std::string b = fs::basename(target);
    return b.size() > 4 && b.compare(b.size() - 4, 4, ".lua") == 0 ? b.substr(0, b.size() - 4) : "";
}
} // namespace

std::string DesktopApp::dir() {
    return users::dataDir("desktop");
}

DesktopApp::~DesktopApp() {
    if (timer)
        lv_timer_delete(timer);
    if (host)
        host->detach();
}

std::string DesktopApp::here() const {
    return folder.empty() ? dir() : fs::join(dir(), folder);
}

std::string DesktopApp::pubHere() const {
    return folder.empty() ? users::publicDesktop() : fs::join(users::publicDesktop(), folder);
}

std::string DesktopApp::title() const {
    return folder.empty() ? login::sessionTitle() : ui::tr(fs::basename(folder).c_str()); // корінь — хто на екрані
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
        });
    fs::Entry e;
    if (folder.empty() && fs::mounted(fs::HOME) && !fs::stat(dir(), e)) // новий користувач: папки столу ще немає
        fs::makeLink(users::dataDir("desktop", true), DEFAULT_WIDGET);
    rebuild();
    host->start();
    // Ярлик додали чи прибрали, поки стіл на екрані (pkg install з оболонки)
    timer = lv_timer_create([](lv_timer_t* t) {
        auto* self = static_cast<DesktopApp*>(lv_timer_get_user_data(t));
        if (self->seen != users::desktopSerial() && ui::AppManager::top() == self && !self->menu->moving())
            self->rebuild();
    }, 1000, this);
}

void DesktopApp::onShow() {
    App::onShow();
    menu->setTitle(title().c_str()); // іконку користувача могли змінити
    if (!folder.empty() && !isDir(here()) && !isDir(pubHere())) { // теку прибрали чи перейменували
        ui::post([this] { close(); });
        return;
    }
    if (shown++) // повернулись (могли додати/прибрати ярлики, віджети)
        rebuild();
    host->setActive(true);
}

void DesktopApp::onHide() {
    host->setActive(false); // не видно — не малюємо
}

int DesktopApp::indexOf(const std::string& widget) const {
    for (size_t i = 0; i < items.size(); i++)
        if (items[i].kind == Kind::Widget && items[i].widget == widget)
            return int(i);
    return -1;
}

std::vector<DesktopApp::Item> DesktopApp::collect() const {
    std::vector<Item> found;
    std::vector<luart::WidgetInfo> widgets;
    bool listed = false;
    const std::vector<std::string> mine = personalKeys(); // спільне з таким ключем — там, куди поклали свій
    // Свій стіл (тека) + спільний; однакова ціль — один раз (свій ярлик важливіший)
    for (bool pub : {false, true}) {
        const std::string d = pub ? pubHere() : here();
        std::vector<fs::Entry> list;
        fs::list(d, list);
        for (const fs::Entry& e : list) {
            if (e.name[0] == '.')
                continue;
            Item it;
            it.file = it.key = fs::join(d, e.name);
            it.dir = e.dir;
            it.pub = pub;
            it.label = e.name;
            if (!e.dir && fs::isLink(it.file)) {
                it.key = fs::readLink(it.file);
                fs::Entry st;
                it.dir = fs::stat(it.key, st) && st.dir;
                it.label = fs::basename(it.key);
                const std::string args = fs::readLinkArgs(it.file);
                if (!args.empty())
                    it.key += " " + args;
            }
            const std::string target = it.target();
            const std::string id = widgetId(target);
            if (!id.empty()) {
                if (!listed) {
                    listed = true;
                    widgets = luart::listWidgets(deskwidgets::KIND);
                }
                const auto w = std::find_if(widgets.begin(), widgets.end(), [&](const luart::WidgetInfo& x) { return x.id == id; });
                if (w == widgets.end())
                    continue; // пакет із віджетом видалено
                it.kind = Kind::Widget;
                it.widget = id;
                it.script = w->path;
                it.label = w->name;
            } else if (it.dir && !fs::isLink(it.file)) { // справжня папка стола — тека (на будь-якому рівні)
                it.kind = Kind::Folder;
                it.icon = LV_SYMBOL_DIRECTORY;
                it.key = fs::join(here(), e.name); // свою й спільну однойменні — разом
                it.label = ui::tr(e.name.c_str());
                it.shared = pub || isDir(fs::join(pubHere(), e.name));
                const auto same = std::find_if(found.begin(), found.end(), [&](const Item& x) { return x.key == it.key; });
                if (same != found.end()) {
                    same->shared = true;
                    continue;
                }
            } else if (it.dir) {
                it.label += "/";
                it.icon = FileManagerApp::iconOf(target, true);
            } else {
                it.icon = FileManagerApp::iconOf(target, false);
                if (target.size() > 4 && target.compare(target.size() - 4, 4, ".lua") == 0) {
                    luart::Manifest m; // назва застосунку з @name
                    luart::readManifest(target, m);
                    if (!m.runnable()) // @requires: чого немає на цьому пристрої — не показувати
                        continue;
                    it.label = m.title();
                    it.script = target;
                }
            }
            if (std::any_of(found.begin(), found.end(), [&](const Item& x) { return x.key == it.key; }))
                continue;
            if (pub && it.kind != Kind::Folder && std::find(mine.begin(), mine.end(), it.key) != mine.end())
                continue;
            found.push_back(it);
        }
    }
    for (size_t i = 0; folder.empty() && i < sizeof(BUILTINS) / sizeof(BUILTINS[0]); i++) {
        Item it;
        it.kind = Kind::Builtin;
        it.builtin = int(i);
        it.key = BUILTINS[i].key;
        it.icon = BUILTINS[i].icon;
        it.label = ui::tr(BUILTINS[i].name);
        found.push_back(it);
    }
    // Звичайний порядок: віджети, ярлики за назвою, вбудоване
    std::stable_sort(found.begin(), found.end(), [](const Item& a, const Item& b) {
        if (a.kind != b.kind)
            return a.kind < b.kind;
        return a.kind != Kind::Builtin && lower(a.label) < lower(b.label);
    });
    // Переставлене руками — як поклали; нове — за останнім свого роду (або попереднього)
    std::vector<std::string> keys;
    if (FILE* f = fs::open(fs::join(here(), ORDER), "r")) {
        char b[512];
        while (fgets(b, sizeof(b), f)) {
            std::string k = b;
            while (!k.empty() && (k.back() == '\n' || k.back() == '\r'))
                k.pop_back();
            keys.push_back(k);
        }
        fs::close(f);
    }
    if (keys.empty())
        return found;
    std::vector<Item> out;
    for (const std::string& k : keys) {
        const auto it = std::find_if(found.begin(), found.end(), [&](const Item& x) { return x.key == k; });
        if (it != found.end()) {
            out.push_back(*it);
            found.erase(it);
        }
    }
    for (const Item& it : found) {
        size_t at = 0;
        for (size_t i = 0; i < out.size(); i++)
            if (out[i].kind <= it.kind)
                at = i + 1;
        out.insert(out.begin() + long(at), it);
    }
    return out;
}

void DesktopApp::rebuild(bool force) {
    seen = users::desktopSerial();
    std::vector<Item> now = collect();
    std::string sign;
    for (const Item& it : now)
        sign += it.key + "\t" + it.label + "\t" + it.icon + "\t" + it.script + "\n";
    if (!force && sign == signature)
        return; // повернулись, а все на місці — не перебудовувати
    const bool first = signature.empty();
    signature = sign;
    const int sel = menu->selected();
    const std::string at = sel >= 0 && sel < int(items.size()) ? items[size_t(sel)].key : "";
    menu->clear();
    items = std::move(now);
    std::vector<luart::WidgetInfo> used;
    for (size_t i = 0; i < items.size(); i++) {
        const Item& it = items[i];
        if (it.kind == Kind::Widget) {
            const std::string id = it.widget;
            luart::WidgetInfo w;
            w.id = id;
            w.path = it.script;
            w.name = it.label;
            used.push_back(w);
            menu->addCard(it.label.c_str(), host->w, host->h, [this, id] { host->tap(id); });
        } else {
            menu->add(it.icon.c_str(), it.label.c_str(), [this, i] { activate(int(i)); });
        }
    }
    host->setWidgets(used);
    for (size_t i = 0; i < items.size(); i++)
        if (items[i].kind == Kind::Widget)
            menu->setCardImage(int(i), host->picture(items[i].widget));
    int to = sel < 0 && !folder.empty() && !first ? -1 : std::min(std::max(sel, 0), int(items.size()) - 1); // -1 — на «назад»
    for (size_t i = 0; i < items.size(); i++)
        if (items[i].key == at)
            to = int(i);
    menu->select(to, false);
}

void DesktopApp::activate(int i) {
    const Item& it = items[size_t(i)];
    if (it.kind == Kind::Builtin)
        BUILTINS[it.builtin].open();
    else if (it.kind == Kind::Folder)
        ui::AppManager::open(new DesktopApp(joinRel(folder, fs::basename(it.key))));
    else if (!FileManagerApp::openPath(it.file))
        ui::notify(std::string(ui::tr("Not found")) + ": " + it.target());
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
    a->add(LV_SYMBOL_PLUS, ui::tr("New folder"), then([this] { newFolder(); }));
    a->add(LV_SYMBOL_IMAGE, ui::tr("Add widget"), then([this] { addWidget(); }));
}

void DesktopApp::itemMenu(int i) {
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
    if (it.kind == Kind::Builtin) { // прибрати не можна — лишається перенести
        a->add(LV_SYMBOL_SHUFFLE, ui::tr("Move"), then([this, key = it.key] { moveItem(key); }));
        a->separator();
        addHereItems(a);
        ui::AppManager::open(a);
        return;
    }
    if (it.kind == Kind::Folder) {
        a->add(LV_SYMBOL_SHUFFLE, ui::tr("Move"), then([this, key = it.key] { moveItem(key); }));
        if (!it.shared) { // спільну частину (теку пакетів) не перенести в іншу теку, не перейменувати й не прибрати
            a->add(LV_SYMBOL_DIRECTORY, ui::tr("To folder"), then([this, it] { toFolder(it); }));
            if (!folder.empty())
                a->add(LV_SYMBOL_HOME, ui::tr("To desktop"), then([this, it] { moveInto(it, ""); }));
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
    if (!folder.empty())
        a->add(LV_SYMBOL_HOME, ui::tr("To desktop"), then([this, it] { moveInto(it, ""); }));
    a->add(LV_SYMBOL_TRASH, ui::tr("Remove"), [this, a, it] {
        ui::post([this, a, it] {
            a->close();
            askRemove(it);
        });
    });
    if (!t.empty()) {
        a->separator();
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
        if (from < int(items.size()) && to < int(items.size()))
            std::swap(items[size_t(from)], items[size_t(to)]);
    }, [this] {
        saveOrder();
        ui::post([this] { rebuild(true); }); // колбеки пунктів пам'ятають номер
    });
}

// .order — у своїй папці (тека пакетів могла бути лише спільною: тоді своя з'являється тут)
void DesktopApp::saveOrder() {
    users::dataDir("desktop", true);
    if (!folder.empty())
        fs::mkdir(here());
    if (FILE* f = fs::open(fs::join(here(), ORDER), "w")) {
        for (const Item& it : items)
            fprintf(f, "%s\n", it.key.c_str());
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
    if (it.pub && !users::sessionAdmin()) { // спільний робочий стіл — усім; прибрати — з паролем root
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
        users::dataDir("desktop", true);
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
    auto* a = new ui::MenuApp(ui::tr("Add widget"));
    for (const luart::WidgetInfo& w : luart::listWidgets(deskwidgets::KIND)) {
        const bool on = indexOf(w.id) >= 0;
        a->add(on ? LV_SYMBOL_OK : LV_SYMBOL_IMAGE, w.name.c_str(), [this, a, w, on] {
            ui::post([this, a, w, on] {
                a->close();
                if (on) {
                    const int i = indexOf(w.id);
                    if (i >= 0)
                        removeNow(items[size_t(i)]);
                    return;
                }
                users::dataDir("desktop", true);
                if (!mkdirs(here()) || fs::makeLink(here(), w.path).empty())
                    return ui::notify(ui::tr("Failed"));
                users::desktopChanged();
                rebuild();
            });
        });
    }
    ui::AppManager::open(a);
}

// Спільний ярлик (пакета) не наш: туди — свій ярлик на ту саму ціль (спільний тоді ховається, collect); свій — переносимо
void DesktopApp::moveInto(const Item& it, const std::string& folderTo) {
    users::dataDir("desktop", true);
    const std::string to = folderTo.empty() ? dir() : fs::join(dir(), folderTo);
    if (!mkdirs(to))
        return ui::notify(ui::tr("Failed"));
    bool ok;
    if (it.kind == Kind::Folder) { // своя тека (спільної частини немає — collect/itemMenu)
        const std::string dst = fs::join(to, fs::basename(it.key));
        if (exists(dst) || isDir(fs::join(folderTo.empty() ? users::publicDesktop() : fs::join(users::publicDesktop(), folderTo), fs::basename(it.key))))
            return ui::notify(ui::tr("Already exists"));
        ok = fs::rename(it.key, dst);
    } else if (it.pub) {
        ok = !fs::makeLink(to, fs::readLink(it.file), fs::readLinkArgs(it.file)).empty();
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
        if (exists(to) || isDir(fs::join(pubHere(), n)))
            return ui::notify(ui::tr("Already exists"));
        if (!fs::rename(it.key, to))
            return ui::notify(ui::tr("Failed"));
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
            if (e.name == ORDER) {
                fs::remove(from);
                continue;
            }
            const std::string to = fs::join(here(), e.name);
            if (exists(to) || !fs::rename(from, to))
                left = true;
        }
        if (left)
            ui::notify(ui::tr("Some items are already on the desktop"));
        else
            fs::remove(it.key);
        users::desktopChanged();
        rebuild();
    }, false);
}
