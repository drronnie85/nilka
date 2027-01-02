#include "menuapp.h"

#include "appmanager.h"

namespace ui {

MenuApp::MenuApp(std::string title, bool back) : App("menu"), title(std::move(title)), back(back) {
}

MenuApp& MenuApp::add(const char* icon, std::string text, Menu::Callback onActivate) {
    return add(RcStr(icon), RcStr(text), onActivate ? std::make_shared<Menu::Callback>(std::move(onActivate)) : nullptr);
}

MenuApp& MenuApp::add(RcStr icon, RcStr text, std::shared_ptr<Menu::Callback> cb) {
    Entry e;
    e.icon = std::move(icon);
    e.text = std::move(text);
    e.cb = std::move(cb);
    growBy4(entries);
    entries.push_back(std::move(e));
    if (menu) // уже відкрито — одразу на екран
        addToMenu(entries.size() - 1);
    return *this;
}

MenuApp& MenuApp::slider(const char* icon, std::string text, const SliderSpec& spec, Menu::ChangeCallback onChange) {
    Entry e;
    e.icon = RcStr(icon);
    e.text = RcStr(text);
    e.s = std::make_shared<Entry::Slide>();
    e.s->spec = spec;
    e.s->onChange = std::move(onChange);
    e.id = nextId++;
    growBy4(entries);
    entries.push_back(std::move(e));
    if (menu)
        addToMenu(entries.size() - 1);
    return *this;
}

void MenuApp::setSliderValue(int i, int value) {
    if (i < 0 || i >= int(entries.size()) || !entries[size_t(i)].s)
        return;
    entries[size_t(i)].s->spec.value = value;
    if (menu)
        menu->setSliderValue(i, value);
}

void MenuApp::addToMenu(size_t i) {
    Entry& e = entries[i];
    if (e.sep) {
        menu->addSeparator(e.text.c_str());
    } else if (e.s) {
        // Значення пам'ятаємо в Entry (перебудова меню — з ним)
        menu->addSlider(e.icon.c_str(), e.text.c_str(), e.s->spec, [this, id = e.id](int v) {
            for (Entry& x : entries)
                if (x.s && x.id == id) {
                    x.s->spec.value = v;
                    if (x.s->onChange) {
                        Menu::ChangeCallback cb = x.s->onChange;
                        cb(v);
                    }
                    return;
                }
        });
    } else {
        menu->add(e.icon, e.text, e.cb);
    }
}

MenuApp& MenuApp::separator(RcStr text) {
    Entry e;
    e.sep = true;
    e.text = std::move(text);
    growBy4(entries);
    entries.push_back(std::move(e));
    if (menu)
        addToMenu(entries.size() - 1);
    return *this;
}

void MenuApp::remove(int i) {
    if (i < 0 || i >= int(entries.size()))
        return;
    entries.erase(entries.begin() + i);
    if (menu)
        menu->remove(i);
}

void MenuApp::clear() {
    entries.clear();
    if (menu)
        menu->clear();
}

void MenuApp::select(int i) {
    if (menu)
        menu->select(i, false);
}

int MenuApp::selected() const {
    return menu ? menu->selected() : -1;
}

void MenuApp::onShow() {
    App::onShow();
    if (onShowCb)
        onShowCb();
}

void MenuApp::setTitle(std::string text) {
    title = std::move(text);
    if (menu)
        menu->setTitle(title.c_str());
}

// Тексти пунктів знає лише той, хто їх додав: верхнє меню оновить він, нижнє закриється
bool MenuApp::onLanguage() {
    if (menu)
        menu->retranslate();
    return false;
}

void MenuApp::setText(int i, RcStr text) {
    if (i < 0 || i >= int(entries.size()))
        return;
    entries[size_t(i)].text = std::move(text);
    if (menu)
        menu->setText(i, entries[size_t(i)].text);
}

void MenuApp::setIcon(int i, RcStr icon) {
    if (i < 0 || i >= int(entries.size()))
        return;
    entries[size_t(i)].icon = std::move(icon);
    if (menu)
        menu->setIcon(i, entries[size_t(i)].icon);
}

void MenuApp::onCreate() {
    menu = std::make_unique<Menu>(screen());
    menu->setTitle(title.c_str());
    if (back) {
        menu->setBack([this] {
            close();
        });
    }
    menu->setOnActivate(onActivateCb);
    for (size_t i = 0; i < entries.size(); i++)
        addToMenu(i);
}

void MenuApp::startMove(int i, Menu::MoveCallback onMove, Menu::Callback onEnd) {
    if (!menu || i < 0 || i >= int(entries.size()))
        return;
    menu->startMove(i, [this, onMove](int from, int to) {
        std::swap(entries[size_t(from)], entries[size_t(to)]);
        if (onMove)
            onMove(from, to);
    }, std::move(onEnd));
}

bool MenuApp::onEvent(const nilka::Event& e) {
    if (menu && menu->moving())
        return menu->handle(e);
    if (e.action == nilka::Action::Menu && onMenuCb) {
        const int i = menu->selected();
        if (i >= 0)
            onMenuCb(i);
        return true;
    }
    return menu->handle(e);
}

void MenuApp::openApp(App* app) {
    AppManager::open(app);
}

} // namespace ui
