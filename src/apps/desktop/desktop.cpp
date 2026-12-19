#include "desktop.h"

#include <ctype.h>

#include <algorithm>

#include <nilka.h>

#include "apps/filemanager/filemanager.h"
#include "apps/login/login.h"
#include "apps/luarunner/luarunner.h"
#include "apps/terminal/terminalapp.h"
#include "system/lua/manifest.h"
#include "system/appmanager.h"
#include "system/dialogs/ask.h"
#include "system/dialogs/auth.h"
#include "system/i18n.h"
#include "system/menuapp.h"
#include "system/notify.h"
#include "system/ui.h"
#include "system/users.h"

namespace fs = nilka::fs;

namespace {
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
    {"settings", LV_SYMBOL_SETTINGS, "Settings", [] { LuaRunnerApp::launch("/rom/apps/settings/settings.lua"); }},
    {"widgets", LV_SYMBOL_PLUS, "Widgets", [] { LuaRunnerApp::launch("/rom/apps/widgets/widgets.lua"); }},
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

void DesktopApp::onCreate() {
    menu = std::make_unique<ui::Menu>(screen());
    menu->setTitle(login::sessionTitle().c_str()); // хто на екрані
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
    if (fs::mounted(fs::HOME) && !fs::stat(dir(), e)) // новий користувач: папки столу ще немає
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
    menu->setTitle(login::sessionTitle().c_str()); // іконку користувача могли змінити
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
    // Свій стіл + спільний; однакова ціль — один раз (свій ярлик важливіший)
    for (bool pub : {false, true}) {
        const std::string d = pub ? users::publicDesktop() : dir();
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
            found.push_back(it);
        }
    }
    for (size_t i = 0; i < sizeof(BUILTINS) / sizeof(BUILTINS[0]); i++) {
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
    if (FILE* f = fs::open(fs::join(dir(), ORDER), "r")) {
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
    int to = std::min(std::max(sel, 0), int(items.size()) - 1);
    for (size_t i = 0; i < items.size(); i++)
        if (items[i].key == at)
            to = int(i);
    menu->select(to, false);
}

void DesktopApp::activate(int i) {
    const Item& it = items[size_t(i)];
    if (it.kind == Kind::Builtin)
        BUILTINS[it.builtin].open();
    else if (!FileManagerApp::openPath(it.file))
        ui::notify(std::string(ui::tr("Not found")) + ": " + it.target());
}

// Довгий тап / Start: Налаштування, Скинути стан, Стерти дані (Lua); Перенести, Прибрати; --- ; Деталі
void DesktopApp::itemMenu(int i) {
    if (i < 0 || i >= int(items.size()))
        return;
    const Item it = items[size_t(i)];
    if (it.kind == Kind::Builtin) // прибрати не можна — лишається перенести
        return moveItem(it.key);
    auto* a = new ui::MenuApp(it.label);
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
    a->add(LV_SYMBOL_SHUFFLE, ui::tr("Move"), [this, a, key = it.key] {
        ui::post([this, a, key] {
            a->close();
            moveItem(key);
        });
    });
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
        users::dataDir("desktop", true);
        if (FILE* f = fs::open(fs::join(dir(), ORDER), "w")) {
            for (const Item& it : items)
                fprintf(f, "%s\n", it.key.c_str());
            fs::close(f);
        }
        ui::post([this] { rebuild(true); }); // колбеки пунктів пам'ятають номер
    });
}

bool DesktopApp::onEvent(const nilka::Event& e) {
    if (!menu->moving() && e.action == nilka::Action::Menu && menu->selected() >= 0) {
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
